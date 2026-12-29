#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>
#include "algorithm_execution_budget.hpp"
#include "assembly_service_movement_acceptance.hpp"
#include "assembly_theatre_rebuild_cases.hpp"
#include "authoritative_world.hpp"
#include "frozen_runtime_catalog.hpp"
#include "mechanism_ids.hpp"
#include "runtime_persistence.hpp"

namespace dillen::tests::assembly_plan_aircraft {

using assembly_service::Entity;
using assembly_service::Integer;
using assembly_service::Require;
using assembly_service::Scenario;
using assembly_service::Value;
using assembly_theatre_rebuild::Member;
using assembly_theatre_rebuild::Probe;
using Object = Value::Object;
using List = Value::List;
using Reference = kernel::MechanismReference;
using Countries = std::map<std::string, Entity>;

struct Fleet
{
    Entity unit;
    Integer ships{};
    Integer score{};
    int group{};
};

using Roster = std::map<std::string, Fleet>;

inline void Position(const Scenario& state, kernel::WorldTransaction& setup, Entity fleet, Entity port)
{
    const auto location = kernel::StableRelationTypeId(Scenario::location);
    const auto prior = state.Related(fleet, Scenario::location);
    Require(prior.size() == 1, "fleet location " + std::to_string(fleet.value));
    if (prior.front() == port) return;
    setup.commands.push_back(kernel::WorldCommand::RemoveRelation(kernel::StableRelationId(location, fleet, prior.front())));
    setup.commands.push_back(kernel::WorldCommand::AddRelation(location, fleet, port));
}

inline void Station(const Scenario& state, const Probe& probe, kernel::WorldTransaction& setup,
    Entity country, Entity port, int group, Roster& roster)
{
    const auto before = roster.size();
    for (const auto navy : state.Related(country, "dillen.country.force_node"))
    {
        if (state.Field<std::string>(navy, "dillen.force.node", "kind") != "navy") continue;
        Position(state, setup, navy, port);
        Fleet fleet{navy, 0, 0, group};
        for (const auto ship : state.Related(navy, "dillen.force.parent", true))
        {
            if (state.Field<std::string>(ship, "dillen.force.node", "kind") != "ship") continue;
            const auto* type = probe.session.StaticDefinitions().Resolve(Member<Reference>(probe.Values(ship), "type"));
            Require(type != nullptr, "ship type " + std::to_string(ship.value));
            const auto flag = [&](const char* name) {
                return type->fields.count(name) && type->fields.at(name) == Value(true);
            };
            const auto& key = std::get<std::string>(type->fields.at("source_key").data);
            ++fleet.ships;
            fleet.score += key == "heavy_cruiser" ? 70 : flag("capital") ? 150
                : flag(group < 0 ? "transport" : "is_sub") ? 0 : 20;
        }
        const auto ref = state.Reference(navy);
        const auto id = std::to_string(static_cast<unsigned>(ref.kind)) + ":" + std::to_string(ref.type)
            + ":" + std::to_string(ref.value);
        Require(roster.emplace(id, fleet).second, "duplicate fleet " + id);
    }
    Require(roster.size() != before, "empty historical navy group " + std::to_string(group));
}

inline Integer RoundEven(Integer numerator, Integer divisor)
{
    const auto magnitude = numerator < 0 ? -numerator : numerator;
    auto whole = magnitude / divisor;
    if (magnitude % divisor > divisor / 2 || (magnitude % divisor == divisor / 2 && whole % 2)) ++whole;
    return numerator < 0 ? -whole : whole;
}

struct Assignment
{
    std::set<std::string> enemies, friends;
    Integer hostile{}, friendly{}, score{};

    void Add(const std::string& id, const Fleet& fleet)
    {
        const bool enemy = fleet.group > 0;
        Require((enemy ? enemies : friends).insert(id).second, "repeated assignment " + id);
        (enemy ? hostile : friendly) += fleet.ships;
        score += enemy ? fleet.score : -fleet.score;
    }

    void Verify(const Probe& probe, Entity head, const Roster& roster, Integer sight, Integer want, bool tactical) const
    {
        const auto& values = probe.Values(head);
        const auto& report = Member<Object>(values, "plan_aircraft");
        const auto name = std::to_string(head.value) + " ";
        const auto check = [&](const char* key, const std::set<std::string>& expected) {
            std::set<std::string> found;
            int last = 0;
            for (const auto& entry : Member<List>(report, key))
            {
                const auto& id = std::get<std::string>(entry.data);
                Require(expected.count(id) && found.insert(id).second, name + key + " unexpected/duplicate " + id);
                const auto group = roster.at(id).group;
                Require(group > 0 ? group >= last : group <= last, name + key + " country order " + id);
                last = group;
            }
            Require(found == expected, name + key + " expected=" + std::to_string(expected.size())
                + " actual=" + std::to_string(found.size()));
        };
        check("enemy_fleets", enemies);
        check("friendly_fleets", friends);
        const auto& sightings = Member<List>(report, "enemy_sightings");
        Require(sightings.size() == enemies.size() && std::all_of(sightings.begin(), sightings.end(),
            [&](const Value& site) { return site == Value(sight); }), name + "enemy sightings");
        Require(Member<Integer>(report, "enemy_ships") == hostile && Member<Integer>(report, "friendly_ships") == friendly
            && Member<Integer>(report, "naval_score") == score, name + "ship census/score expected=" + std::to_string(score)
            + " actual=" + Scenario::Describe(report.get("naval_score")));
        Object expected{{"interceptor", Value(want)}, {tactical ? "tactical_bomber" : "cas", Value(want)}};
        if (const auto naval = RoundEven(score, 1000)) expected["naval_bomber"] = Value(naval);
        if (const auto multi = RoundEven(score + (tactical ? 1000 * want : 0), 2000)) expected["multi_role"] = Value(multi);
        const auto& actual = Member<Object>(Member<Object>(values, "plan"), "min");
        for (const auto& [key, number] : expected)
            Require(actual.count(key) && actual.at(key) == number, name + key + " expected=" + Scenario::Describe(&number)
                + " actual=" + Scenario::Describe(actual.get(key)));
        Require(actual == expected, name + "stale/extra plan.min entries");
    }
};

inline void FleetPolicy(const kernel::FrozenRuntimeCatalog& catalog)
{
    const auto* definition = catalog.FindDefinition(kernel::StableMechanismDefinitionId(
        kernel::StableMechanismTypeId("dillen.ai.scheduler"), "dillen.ai.default"));
    Require(definition != nullptr, "missing AI definition");
    const auto* algorithm = catalog.FindAlgorithm(definition->algorithm, definition->algorithmVersion);
    const auto* scripts = catalog.Scripts();
    Require(algorithm && scripts, "missing naval distribution policy");
    const auto call = [&](const char* entry, const Object& frame) {
        runtime::AlgorithmExecutionBudget budget(algorithm->executionPolicy);
        const auto charge = [&](std::size_t work) {
            return work <= UINT32_MAX && budget.Consume(static_cast<std::uint32_t>(work));
        };
        Value result;
        std::string message;
        const auto ok = scripts->Invoke(entry, Value(frame), kernel::MechanismValueKind::List, charge, result, message);
        Require(ok, std::string(entry) + ": " + message);
        return std::get<List>(result.data);
    };
    const auto route = [](Integer count) {
        return Value(Object{{"transports", Value(count)}, {"path", Value(List{Value(Integer{11226})})}});
    };
    const auto owner = [&](Integer priority, Integer count) {
        return Value(Object{{"priority", Value(priority)}, {"position", Value(Integer{1})},
            {"routes", Value(List{route(count)})}});
    };
    const auto paths = call("plan_fleet_paths", {{"owners", Value(List{owner(1, 21), owner(0, 20)})}});
    Require(paths == List{route(20), route(21)}, "declared war should precede planning-only targets");
    const auto reach = call("plan_fleet_port", {{"id", Value(Integer{5020})}, {"level", Value(Integer{2})},
        {"paths", Value(List{route(20)})}});
    Require(reach.size() == 1, "Dalian sea route missing");
    const auto& edge = std::get<Object>(reach.at(0).data);
    Require(Member<Integer>(edge, "bases") == 2 && Member<Integer>(edge, "distance") == 98,
        "naval distance or port capacity");
    const auto east = Value(Object{{"id", Value("east")}, {"order", Value(Integer{2})},
        {"enemy_ships", Value(Integer{10})}, {"legal", Value(List{Value("screen")})},
        {"ports", Value(List{Value(List{})})}});
    const auto west = Value(Object{{"id", Value("west")}, {"order", Value(Integer{1})},
        {"enemy_ships", Value(Integer{0})}, {"legal", Value(List{Value("sub")})},
        {"ports", Value(List{Value(reach)})}});
    const auto fleet = [&](const char* name, bool submarine) {
        const auto lineage = submarine ? List{Value("corps"), Value("east")} : List{};
        return Value(Object{{"id", Value(name)}, {"key", Value(name)}, {"lineage", Value(lineage)},
            {"ships", Value(List{Value(Object{{"sub", Value(submarine)}})})}});
    };
    const auto order = [](const char* unit, const char* head) {
        return Value(Object{{"unit", Value(unit)}, {"head", Value(head)}});
    };
    Object frame{{"units", Value(List{fleet("veto", true), fleet("sub", true), fleet("screen", false)})},
        {"heads", Value(List{east, west})}, {"paths", Value(List{route(19)})}};
    Require(call("plan_fleet_distribute", frame) == List{order("screen", "east")}, "19 transports or surface share");
    frame["paths"] = Value(List{route(40)});
    Require(call("plan_fleet_distribute", frame) == List{order("screen", "east"), order("sub", "west")},
        "submarine weight, topmost headquarters or unauthorized reparent");
    frame["paths"] = Value(List{route(20)});
    Require(call("plan_fleet_distribute", frame) == List{order("screen", "east"), order("sub", "west")},
        "twentieth transport did not trigger a move");
}

inline void DistributionPolicy(const kernel::FrozenRuntimeCatalog& catalog)
{
    const auto* definition = catalog.FindDefinition(kernel::StableMechanismDefinitionId(
        kernel::StableMechanismTypeId("dillen.ai.scheduler"), "dillen.ai.default"));
    Require(definition && definition->algorithm == kernel::StableAlgorithmId("dillen.ai.tick"), "missing AI tick");
    const auto* algorithm = catalog.FindAlgorithm(definition->algorithm, definition->algorithmVersion);
    const auto* scripts = catalog.Scripts();
    Require(algorithm && scripts, "missing AI policy or prepared scripts");
    {
        List fleets;
        for (Integer site = 0; site <= 130; ++site)
            fleets.emplace_back(Object{{"location", Value(site)}, {"outlet", Value(site)}});
        const Value owner(Object{{"fleets", Value(std::move(fleets))}});
        runtime::AlgorithmExecutionBudget budget(algorithm->executionPolicy);
        const auto charge = [&](std::size_t work) {
            return work <= UINT32_MAX && budget.Consume(static_cast<std::uint32_t>(work));
        };
        Value result;
        std::string message;
        const auto ok = scripts->Invoke("plan_aircraft_origins", Value(List{owner, owner}),
            kernel::MechanismValueKind::List, charge, result, message);
        Require(ok, "failed to group aircraft origins: " + message);
        const auto& groups = std::get<List>(result.data);
        Require(groups.size() == 3, "missing or repeated aircraft origins");
        Integer site = 1;
        for (const auto& group : groups)
        {
            const auto& origins = std::get<Object>(group.data);
            Require(origins.size() == (site == 129 ? 2u : 64u), "incorrect aircraft mapping batch size");
            for (std::size_t index = 0; index < origins.size(); ++index, ++site)
                Require(Member<Integer>(Member<Object>(origins, std::to_string(site)), "id") == site,
                    "aircraft origin lost or duplicated across batches");
        }
    }
    const auto unit = [](const char* key, const char* kind, List parts, List lineage) {
        return Value(Object{{"id", Value(key)}, {"key", Value(key)}, {"kind", Value(kind)},
            {"parts", Value(std::move(parts))}, {"lineage", Value(std::move(lineage))}});
    };
    const auto order = [](const char* key) { return Value(Object{{"unit", Value(key)}, {"head", Value("home")}}); };
    const auto peer = [](const char* tag) {
        return Value(Object{{"tag", Value(tag)}, {"masters", Value(List{})}, {"factions", Value(List{})},
            {"owns", Value(Integer{1})}, {"exile", Value(false)}});
    };
    const Value beside(Object{{"id", Value(Integer{3})}, {"holders", Value(List{Value("BBB")})},
        {"rebels", Value(Integer{0})}, {"regions", Value(List{})}});
    const Value coast(Object{{"id", Value(Integer{1})}, {"borders", Value(List{beside})}});
    const List legal{Value("drop"), Value("mixed"), Value("orphan"), Value("fighter")};
    const Value home(Object{{"id", Value("home")}, {"order", Value(Integer{1})}, {"area", Value(List{coast})},
        {"jurisdiction", Value(List{Value(Integer{1})})}, {"min", Value(Object{})}, {"legal", Value(legal)}});
    const Value away(Object{{"id", Value("away")}, {"order", Value(Integer{2})}, {"area", Value(List{})},
        {"jurisdiction", Value(List{Value(Integer{2})})}, {"legal", Value(legal)},
        {"min", Value(Object{{"strategic_bomber", Value(Integer{10})}, {"tactical_bomber", Value(Integer{10})}})}});
    const List chain{Value("corps"), Value("away")};
    Object frame{{"tag", Value("AAA")}, {"peers", Value(List{peer("AAA"), peer("BBB")})},
        {"attackers", Value(List{})}, {"defenders", Value(List{})}, {"allies", Value(List{})},
        {"fellows", Value(List{})}, {"partners", Value(List{})}, {"undeclared", Value(List{})},
        {"targets", Value(List{Value(Object{{"tag", Value("BBB")}})})}, {"impassable", Value(List{})},
        {"capital", Value(List{Value(Integer{1})})}, {"heads", Value(List{away, home})},
        {"units", Value(List{unit("orphan", "air", {Value("strategic_bomber")}, {}),
            unit("mixed", "air", {Value("interceptor"), Value("tactical_bomber")}, chain),
            unit("drop", "division", {Value("paratrooper_brigade")}, chain),
            unit("fighter", "air", {Value("interceptor")}, chain),
            unit("veto", "air", {Value("transport_plane")}, chain)})}};
    const auto verify = [&](const List& expected, const char* reason) {
        runtime::AlgorithmExecutionBudget budget(algorithm->executionPolicy);
        const auto charge = [&](std::size_t work) {
            return work <= UINT32_MAX && budget.Consume(static_cast<std::uint32_t>(work));
        };
        Value result;
        std::string message;
        const bool ok = scripts->Invoke("plan_aircraft_distribute", Value(frame), kernel::MechanismValueKind::List,
            charge, result, message);
        Require(ok && result == Value(expected), std::string(reason) + " " + message);
    };
    verify({order("drop"), order("mixed"), order("orphan")}, "capital, mixed war candidate, orphan or move-once");
    frame["allies"] = Value(List{Value("BBB")});
    verify({order("drop"), order("orphan")}, "ally treated as a war candidate");
    frame["allies"] = Value(List{});
    frame["impassable"] = Value(List{Value(Object{{"origin", Value(Integer{3})},
        {"destinations", Value(List{Value(Integer{1})})}})});
    verify({order("drop"), order("orphan")}, "impassable frontier treated as a war candidate");
    auto shortage = std::get<Object>(home.data);
    shortage["min"] = Value(Object{{"tactical_bomber", Value(Integer{12})}});
    frame["heads"] = Value(List{away, Value(shortage)});
    frame["units"] = Value(List{
        unit("drop", "air", {Value("transport_plane"), Value("tactical_bomber")}, chain),
        unit("mixed", "air", {Value("tactical_bomber")}, chain)});
    verify({order("drop"), order("mixed")}, "capital pull incorrectly counted against the next gain");
}

inline bool Check(host::StandaloneSession& session, const Countries& countries, std::uint64_t worldId,
    const kernel::AlgorithmExecutionPolicy& policy, const kernel::AlgorithmExecutionPolicy& commandPolicy,
    const std::vector<std::uint8_t>& opening)
{
    std::string stage = "distribution policy";
    try
    {
        FleetPolicy(session.Runtime().Catalog());
        DistributionPolicy(session.Runtime().Catalog());
        stage = "1936 opening";
        const auto revision = session.Runtime().Query().Revision();
        world::AuthoritativeWorld branch;
        runtime::KernelRuntime sandbox(branch, session.Runtime().Catalog(), runtime::WorldEventRetention::DispatchOnly);
        const Scenario state{sandbox, policy, commandPolicy};
        const Entity world{worldId};
        const Probe probe{session, sandbox, world, policy, commandPolicy};
        const persistence::RuntimePersistenceService storage;
        const auto loaded = storage.Load(sandbox, opening);
        Require(static_cast<bool>(loaded), "load " + loaded.message);
        const auto japan = countries.at("JAP");
        const auto districts = probe.Read(japan);
        const auto mainland = districts.headquarters.at(5020), home = districts.headquarters.at(5315);
        const auto dalian = districts.provinces.at(5020), tokyo = districts.provinces.at(5315);
        const auto osaka = districts.provinces.at(5370), suwon = districts.provinces.at(5182);
        const auto area = [&](Entity port) {
            Require(state.Field<bool>(port, "dillen.supply.province", "supply_area_known"), "unknown supply area");
            return state.Field<Reference>(port, "dillen.supply.province", "supply_area");
        };
        Require(districts.headquarters.size() == 2 && area(tokyo) == area(osaka) && !(area(tokyo) == area(dalian)),
            "expected two headquarters and separate mainland/capital supply areas");
        probe.Apply("dillen.ai.session::initialize", world, {countries.at("GER")});
        probe.Apply("dillen.ai.lua.agents::bind", japan, {world});
        const auto update = [&] { return probe.Apply("dillen.ai.aircraft::update", japan, {world}); };
        stage = "JAP opening bind/assess/update";
        probe.Apply("dillen.ai.planning::assess", japan, {world});
        const auto original = std::map<std::uint64_t, Object>{{mainland.value, probe.Values(mainland)}, {home.value, probe.Values(home)}};
        auto levels = state.Field<Object>(japan, "dillen.country.projects", "levels");
        const auto granted = [&](const char* name) { return levels.count(name) && Member<Integer>(levels, name) > 0; };
        Require(granted("single_engine_aircraft_design") && granted("twin_engine_aircraft_design"), "missing JAP design levels");
        update();
        Integer assigned = 0;
        for (const auto head : {mainland, home})
        {
            const auto& prior = original.at(head.value);
            const auto& assessment = Member<Object>(prior, "plan_assessment");
            const auto want = (Member<Integer>(assessment, "land_brigades") + 3 * Member<Integer>(assessment, "division_need")) / 40;
            const auto& values = probe.Values(head);
            const auto& report = Member<Object>(values, "plan_aircraft");
            const auto score = Member<Integer>(report, "naval_score");
            assigned += Member<Integer>(report, "friendly_ships");
            Object expected{{"interceptor", Value(want)}, {"tactical_bomber", Value(want)}};
            const auto naval = RoundEven(score, 1000), multi = RoundEven(score + want * 1000, 2000);
            if (naval && granted("nav_development")) expected["naval_bomber"] = Value(naval);
            if (multi && granted("multi_role_fighter_development")) expected["multi_role"] = Value(multi);
            auto plan = Member<Object>(prior, "plan");
            plan["min"] = Value(expected);
            Require(want > 0 && Member<Object>(values, "plan") == plan && Member<Object>(values, "plan_assessment") == assessment,
                "historical plan/assessment mismatch " + std::to_string(head.value) + " want=" + std::to_string(want));
        }
        Require(assigned > 0, "no historical friendly ships assigned");

        const auto minimum = [&] { return Member<Object>(Member<Object>(probe.Values(home), "plan"), "min"); };
        const auto force = [&](const Object& request, bool allowed) {
            auto args = state.Arguments(japan, {});
            args.inputs["request"] = Value(Object{{"headquarters", Value(state.Reference(home))}, {"min", Value(request)}});
            const auto result = sandbox.ApplyContextProgram(kernel::StableContextProgramId("dillen.assembly.theatre::set_plan_forces"),
                std::nullopt, args, sandbox.Query().Tick(), commandPolicy);
            Require(static_cast<bool>(result) == allowed, "set_plan_forces " + result.precondition.message + " " + result.effects.message);
        };
        stage = "signed command gate";
        const Object seed{{"infantry_brigade", Value(Integer{4})}, {"naval_bomber", Value(Integer{-2})},
            {"multi_role", Value(Integer{-1})}};
        force(seed, true);
        Require(minimum() == seed, "negative naval/multi not committed");
        for (const auto* key : {"interceptor", "tactical_bomber", "cas", "infantry_brigade"})
        {
            stage = std::string("reject negative ") + key;
            force({{key, Value(Integer{-1})}}, false);
            Require(minimum() == seed, "rejection changed plan.min");
        }

        kernel::WorldTransaction setup;
        const auto put = [&](Entity entity, const char* type, const char* field, Value value) {
            const auto component = kernel::StableComponentTypeId(type);
            const auto slot = sandbox.Catalog().ResolveComponentFieldSlot(component, 1, field);
            Require(slot.has_value(), std::string(type) + "." + field);
            setup.commands.push_back(kernel::WorldCommand::SetComponentField(entity, component, *slot, std::move(value)));
        };
        const auto commit = [&] {
            const auto result = sandbox.ApplyImmediate(setup, sandbox.Query().Tick());
            Require(static_cast<bool>(result), "fixture command=" + std::to_string(result.commandIndex)
                + " status=" + std::to_string(static_cast<int>(result.status)));
            setup = {};
        };
        const auto district = [&](Entity head, Entity port, Integer land) {
            auto values = probe.Values(head);
            Require(Member<bool>(Member<Object>(values, "plan"), "active"), "inactive bound plan");
            auto partition = Member<Object>(values, "theatre_partition");
            partition["area"] = Value(List{Value(state.Reference(port))});
            values["theatre_partition"] = Value(std::move(partition));
            values["plan_assessment"] = Value(Object{{"land_brigades", Value(land)}, {"division_need", Value(Integer{1})}});
            put(head, "dillen.force.node", "values", Value(std::move(values)));
        };
        stage = "player guard and unknown supply areas";
        for (const auto* key : {"single_engine_aircraft_design", "twin_engine_aircraft_design",
            "multi_role_fighter_development", "cas_development", "nav_development"})
            levels[key] = Value(Integer{1});
        put(japan, "dillen.country.projects", "levels", Value(levels));
        district(mainland, dalian, 37);
        district(home, tokyo, 117);
        for (const auto port : {dalian, tokyo}) put(port, "dillen.supply.province", "supply_area_known", Value(false));
        put(world, "dillen.ai.session", "player", Value(state.Reference(japan)));
        commit();
        Require(update().effects.commands.empty() && minimum() == seed, "player plan overwritten");
        put(world, "dillen.ai.session", "player", Value(state.Reference(countries.at("GER"))));
        commit();
        update();
        Assignment{}.Verify(probe, mainland, {}, 0, 1, true);
        Assignment{}.Verify(probe, home, {}, 0, 3, true);

        stage = "formal, undeclared, strategy, co-belligerent and alliance";
        for (const auto port : {dalian, tokyo}) put(port, "dillen.supply.province", "supply_area_known", Value(true));
        Roster roster;
        Station(state, probe, setup, japan, tokyo, -1, roster);
        Station(state, probe, setup, countries.at("ENG"), tokyo, -2, roster);
        Station(state, probe, setup, countries.at("FRA"), dalian, 1, roster);
        Station(state, probe, setup, countries.at("USA"), dalian, 2, roster);
        Station(state, probe, setup, countries.at("GER"), dalian, 3, roster);
        Station(state, probe, setup, countries.at("CHI"), tokyo, 0, roster);
        const auto before = state.Related(japan, "dillen.war.attacker", true);
        state.CommitContact(setup, world, japan, countries.at("FRA"));
        setup = {};
        const auto wars = state.Related(japan, "dillen.war.attacker", true);
        const auto conflict = std::find_if(wars.begin(), wars.end(), [&](Entity war) {
            return std::find(before.begin(), before.end(), war) == before.end();
        });
        Require(conflict != wars.end(), "missing fixture war");
        setup.commands.push_back(kernel::WorldCommand::AddRelation(kernel::StableRelationTypeId("dillen.war.attacker"),
            *conflict, countries.at("ENG")));
        const auto alliance = kernel::StableRelationTypeId("dillen.diplomacy.alliance");
        setup.commands.push_back(kernel::WorldCommand::AddRelation(alliance, japan, countries.at("CHI")));
        setup.commands.push_back(kernel::WorldCommand::AddRelation(alliance, countries.at("CHI"), japan));
        put(world, "dillen.world.province_effects", "undeclared_regions", Value(List{
            Value(Object{{"attacker", Value("USA")}, {"defender", Value("JAP")}, {"region", Value(Integer{1})}})}));
        put(japan, "dillen.country.ai", "war_targets", Value(List{Value(Object{{"tag", Value("GER")}}),
            Value(Object{{"tag", Value("USA")}}), Value(Object{{"tag", Value("FRA")}})}));
        commit();
        update();
        Assignment east, west;
        for (const auto& [id, fleet] : roster)
            if (fleet.group) (fleet.group > 0 ? west : east).Add(id, fleet);
        Require(east.score < -4000 && west.score > 1000, "missing signed naval coverage");
        west.Verify(probe, mainland, roster, 5020, 1, true);
        east.Verify(probe, home, roster, 0, 3, true);
        const auto order = Member<List>(Member<Object>(probe.Values(mainland), "plan_aircraft"), "enemy_fleets");

        stage = "Suwon to Dalian/Osaka: capital area and cumulative enemy load";
        district(home, osaka, 117);
        for (const auto& [id, fleet] : roster) Position(state, setup, fleet.unit, suwon);
        levels["twin_engine_aircraft_design"] = Value(Integer{0});
        put(japan, "dillen.country.projects", "levels", Value(levels));
        commit();
        const auto level = [&](Entity port) {
            return Member<Integer>(state.Field<Object>(port, "dillen.map.buildings", "levels"), "naval_base");
        };
        const auto westLevel = level(dalian), eastLevel = level(osaka);
        Require(westLevel > 0 && eastLevel > 0, "missing naval bases");
        west = {};
        for (const auto& item : order)
        {
            const auto& id = std::get<std::string>(item.data);
            const auto& fleet = roster.at(id);
            const auto westCost = 426 * std::max<Integer>(1000, (west.hostile + fleet.ships) * 1000 / westLevel);
            const auto eastCost = 760 * std::max<Integer>(1000, (east.hostile + fleet.ships) * 1000 / eastLevel) / 5;
            const bool westFirst = Member<Integer>(districts.stamps.at(5020), "order") < Member<Integer>(districts.stamps.at(5315), "order");
            (westCost < eastCost || (westCost == eastCost && westFirst) ? west : east).Add(id, fleet);
        }
        Require(west.hostile && east.hostile, "fixture did not split enemy load");
        update();
        west.Verify(probe, mainland, roster, 5182, 1, false);
        east.Verify(probe, home, roster, 5182, 3, false);

        stage = "negative ties to even and CAS excluded from multi-role";
        std::map<Integer, std::set<std::string>> sums{{0, {}}};
        for (const auto& [id, fleet] : roster)
        {
            if (sums.count(2500)) break;
            if (fleet.group >= 0 || !fleet.score) continue;
            const auto prior = sums;
            for (const auto& [amount, ids] : prior)
            {
                const auto next = amount + fleet.score;
                if (next <= 2500 && !sums.count(next)) sums.emplace(next, ids).first->second.insert(id);
            }
        }
        Require(sums.count(2500), "no historical fleet subset for -2.5 tie");
        east = {};
        west = {};
        for (const auto& [id, fleet] : roster)
        {
            if (!fleet.group) continue;
            const bool inOsaka = sums.at(2500).count(id) != 0;
            (inOsaka ? east : west).Add(id, fleet);
            Position(state, setup, fleet.unit, inOsaka ? osaka : dalian);
        }
        commit();
        update();
        west.Verify(probe, mainland, roster, 5020, 1, false);
        east.Verify(probe, home, roster, 0, 3, false);
        Require(Member<Integer>(minimum(), "naval_bomber") == -2 && Member<Integer>(minimum(), "multi_role") == -1,
            "wrong negative round or CAS counted as tactical");

        stage = "save, reload and unchanged replay";
        const auto first = probe.Values(mainland), second = probe.Values(home);
        std::vector<std::uint8_t> bytes;
        const auto saved = storage.Save(sandbox, bytes);
        Require(saved && !bytes.empty(), "save " + saved.message);
        const auto restored = storage.Load(sandbox, bytes);
        Require(static_cast<bool>(restored), "reload " + restored.message);
        Require(probe.Values(mainland) == first && probe.Values(home) == second, "plan/report changed across save");
        Require(update().effects.commands.empty(), "unchanged replay issued commands");

        stage = "distribution: historical JAP formations and existing superiors";
        constexpr auto parent = "dillen.force.parent";
        constexpr auto node = "dillen.force.node";
        constexpr auto reparent = "dillen.force.commands::reparent";
        const auto distribute = [&] { return probe.Apply("dillen.ai.aircraft::distribute", japan, {world}); };
        const auto under = [&](Entity unit, Entity head) {
            return state.Related(unit, parent) == std::vector<Entity>{head};
        };
        const auto place = [&](Entity unit, Entity head) {
            if (!under(unit, head)) state.Apply(reparent, state.Arguments(unit, {japan, head}));
            Require(under(unit, head), "fixture reparent failed");
        };
        stage = "distribution: surface fleets and enemy convoy routes";
        const auto distributeFleets = [&] { return probe.Apply("dillen.ai.navy::distribute", japan, {world}); };
        std::map<Entity, std::vector<Entity>> protectedParents;
        std::map<Entity, std::vector<Entity>> sites;
        unsigned domestic = 0;
        for (const auto& entry : roster)
        {
            const auto& fleet = entry.second;
            if (fleet.group != -1 || !state.Predicate(reparent, state.Arguments(fleet.unit, {japan, mainland}))
                || (!under(fleet.unit, home) && !state.Predicate(reparent, state.Arguments(fleet.unit, {japan, home}))))
            {
                protectedParents.emplace(fleet.unit, state.Related(fleet.unit, parent));
                continue;
            }
            stage = "distribution: preparing " + entry.first;
            place(fleet.unit, home);
            sites.emplace(fleet.unit, state.Related(fleet.unit, Scenario::location));
            ++domestic;
        }
        Require(domestic > 1, "historical Japanese fleet roster");
        std::vector<std::uint8_t> deployed;
        Require(static_cast<bool>(storage.Save(sandbox, deployed)), "save fleet distribution fixture");
        stage = "distribution: reassigning historical fleets";
        const auto changes = distributeFleets();
        Require(!changes.effects.commands.empty(), "no fleet sent to the threatened theatre");
        unsigned shifted = 0;
        for (const auto& entry : roster)
        {
            const auto& fleet = entry.second;
            if (protectedParents.count(fleet.unit))
                Require(protectedParents.at(fleet.unit) == state.Related(fleet.unit, parent), "moved a foreign or protected fleet");
            else if (under(fleet.unit, mainland))
            {
                Require(state.Related(fleet.unit, Scenario::location) == sites.at(fleet.unit),
                    "fleet changed sea area on reassignment");
                ++shifted;
            }
            else Require(under(fleet.unit, home), "unassigned domestic fleet");
        }
        std::vector<std::uint8_t> moved, replayed;
        Require(shifted > 0 && storage.Save(sandbox, moved) && storage.Load(sandbox, deployed), "save and restore fleet roster");
        distributeFleets();
        Require(storage.Save(sandbox, replayed) && replayed == moved, "non-deterministic fleet distribution");
        Require(static_cast<bool>(storage.Load(sandbox, bytes)), "restore air distribution fixture");
        std::cout << "ASSEMBLY_PLAN_FLEETS JAP fleets=" << domestic << " shifted=" << shifted
                  << " protected=" << protectedParents.size() << " replay=ok" << std::endl;
        stage = "distribution: aircraft";
        const auto design = [&](const char* key) {
            const auto type = kernel::StableStaticDefinitionTypeId("dillen.unit.definition");
            const auto ref = kernel::MakeStaticDefinitionReference(type,
                kernel::StableStaticDefinitionId(type, std::string("dillen.unit.") + key));
            Require(session.StaticDefinitions().Resolve(ref) != nullptr, std::string("missing design ") + key);
            return ref;
        };
        const auto tactical = design("tactical_bomber"), naval = design("naval_bomber");
        std::vector<Entity> bombers;
        Entity transport{}, plane{};
        for (const auto unit : state.Related(japan, "dillen.country.force_node"))
        {
            if (state.Field<std::string>(unit, node, "kind") != "air") continue;
            const auto parts = state.Related(unit, parent, true);
            if (parts.size() != 1 || state.Field<std::string>(parts.front(), node, "kind") != "wing") continue;
            const auto& model = Member<Reference>(probe.Values(parts.front()), "type");
            if (model == tactical) bombers.push_back(unit);
            else if (model == naval && !transport.value)
            {
                transport = unit;
                plane = parts.front();
            }
        }
        Require(bombers.size() == 5 && transport.value, "expected five historical tactical groups and a naval wing");
        for (const auto unit : bombers) place(unit, home);
        place(transport, mainland);
        const auto station = state.Related(transport, Scenario::location);
        const auto airbase = state.Related(transport, Scenario::base);
        auto wing = probe.Values(plane);
        wing["type"] = Value(design("transport_plane"));
        put(plane, node, "values", Value(wing));
        const auto demand = [&](Entity head, Entity seat, Integer want, List area) {
            auto values = probe.Values(head);
            auto partition = Member<Object>(values, "theatre_partition");
            partition["area"] = Value(List{Value(state.Reference(seat))});
            values["theatre_partition"] = Value(std::move(partition));
            auto plan = Member<Object>(values, "plan");
            plan["area"] = Value(std::move(area));
            plan["min"] = Value(Object{{"tactical_bomber", Value(want)}});
            values["plan"] = Value(std::move(plan));
            put(head, node, "values", Value(std::move(values)));
        };
        demand(mainland, dalian, 2, {});
        demand(home, tokyo, 2, {});
        put(world, "dillen.ai.session", "player", Value(state.Reference(japan)));
        commit();
        Require(distribute().effects.commands.empty() && under(transport, mainland), "player aircraft reassigned");
        put(world, "dillen.ai.session", "player", Value(state.Reference(countries.at("GER"))));
        commit();

        stage = "distribution: capital pull and bilateral gain 3 then 1";
        const auto at = [&](Entity head) {
            return std::count_if(bombers.begin(), bombers.end(), [&](Entity unit) { return under(unit, head); });
        };
        const auto westPlan = Member<Object>(probe.Values(mainland), "plan");
        const auto eastPlan = Member<Object>(probe.Values(home), "plan");
        distribute();
        Require(under(transport, home) && under(plane, transport) && probe.Values(plane) == wing
            && state.Related(transport, Scenario::location) == station && state.Related(transport, Scenario::base) == airbase,
            "capital recall did not preserve the formation, station and base");
        Require(at(mainland) == 1 && at(home) == 4 && Member<Object>(probe.Values(mainland), "plan") == westPlan
            && Member<Object>(probe.Values(home), "plan") == eastPlan, "gain threshold, bilateral tallies or unchanged demand");
        Require(distribute().effects.commands.empty(), "balanced pass reassigned units");

        stage = "distribution: tactical war frontier and command veto";
        const auto control = kernel::StableRelationTypeId(Scenario::control);
        std::set<std::uint64_t> border;
        for (const bool incoming : {false, true})
        {
            for (const auto neighbor : state.Related(suwon, "dillen.map.borders", incoming))
            {
                if (state.Field<Integer>(neighbor, Scenario::geography, "is_sea") != 0
                    || state.Related(neighbor, Scenario::control, true) != std::vector<Entity>{japan}
                    || !border.insert(neighbor.value).second) continue;
                setup.commands.push_back(kernel::WorldCommand::RemoveRelation(kernel::StableRelationId(control, japan, neighbor)));
                setup.commands.push_back(kernel::WorldCommand::AddRelation(control, countries.at("FRA"), neighbor));
            }
        }
        Require(!border.empty(), "no land borders at Suwon");
        demand(mainland, dalian, 0, {Value(state.Reference(suwon))});
        demand(home, tokyo, 5, {});
        const auto blocked = *std::find_if(bombers.begin(), bombers.end(), [&](Entity unit) { return under(unit, home); });
        put(blocked, Scenario::movement, "status", Value("moving"));
        commit();
        state.Predicate(reparent, state.Arguments(blocked, {japan, mainland}), false);
        distribute();
        Require(at(mainland) == 4 && at(home) == 1 && under(blocked, home) && under(transport, home),
            "war exception lost, moved a group twice, or bypassed reparent legality");
        Require(session.Runtime().Query().Revision() == revision, "modified original world");
        std::cout << "ASSEMBLY_PLAN_AIRCRAFT fleets=" << roster.size() << " enemy=" << west.enemies.size()
            << " signed_score=" << east.score << std::endl;
        return true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_PLAN_AIRCRAFT_FAILED " << stage << " " << error.what() << std::endl;
        return false;
    }
}

}
