#pragma once

#include "assembly_service_movement_acceptance.hpp"

namespace dillen::tests::assembly_air_return {

using assembly_service::Deployment;
using assembly_service::Entity;
using assembly_service::Integer;
using assembly_service::Require;
using assembly_service::Scenario;
using assembly_service::Value;
using Countries = std::map<std::string, Entity>;
using Entities = std::vector<Entity>;
using Object = Value::Object;
using Reference = kernel::MechanismReference;
using Save = std::vector<std::uint8_t>;
using Policy = kernel::AlgorithmExecutionPolicy;

struct Cases
{
    const Scenario& state;
    Entity world;
    static constexpr auto node = "dillen.force.node";
    static constexpr auto parent = "dillen.force.parent";
    static constexpr auto passenger = "dillen.force.carried_by";
    static constexpr auto mission = Scenario::mission;
    static constexpr auto movement = Scenario::movement;
    static constexpr auto transport = Scenario::transport;
    static constexpr auto order = "dillen.force.missions::air_order";
    static constexpr auto move = "dillen.force.missions::air_move";
    static constexpr auto rebase = "dillen.force.missions::air_rebase";
    static constexpr auto embark = "dillen.force.missions::air_embark";
    static constexpr auto unload = "dillen.force.missions::air_disembark";

    Integer Now() const
    {
        return state.Field<Integer>(world, "dillen.world.clock", "origin_units")
            + static_cast<Integer>(state.engine.Query().Tick()) - state.Field<Integer>(world, "dillen.world.clock", "origin_tick");
    }

    Integer Source(Entity site) const
    {
        return state.Field<Integer>(site, Scenario::geography, "source_id");
    }

    Entity At(Entity unit) const
    {
        const auto sites = state.Related(unit, Scenario::location);
        Require(sites.size() == 1, "ambiguous location " + std::to_string(unit.value));
        return sites.front();
    }

    runtime::SemanticEffectArguments Order(const Deployment& flight, const char* kind, Integer hours) const
    {
        auto args = state.Arguments(flight.unit, {flight.country, flight.destination});
        args.inputs.emplace("request", Value(Object{
            {"kind", Value(kind)}, {"province", Value(Source(flight.destination))}, {"shape", Value("point")},
            {"start", Value(Now())}, {"end", Value(Now() + hours)}, {"period", Value(Integer{2})},
            {"stance", Value(Integer{1})}, {"radius", Value(0.0)}, {"width", Value(0.0)}, {"angle", Value(0.0)},
            {"targets", Value(Value::List{})}}));
        return args;
    }

    Deployment Select(const Countries& countries) const
    {
        for (const auto* tag : {"USA", "ENG", "GER", "SOV", "JAP"})
        {
            const auto actor = countries.at(tag);
            Entities bases;
            for (const auto site : state.Related(actor, Scenario::control))
                if (state.Built(site, "air_base") && state.Field<bool>(site, Scenario::geography, "has_position"))
                    bases.push_back(site);
            for (const auto unit : state.Related(actor, "dillen.country.force_node"))
            {
                if (state.Field<std::string>(unit, node, "kind") != "air"
                    || state.Field<std::string>(unit, movement, "status") != "idle"
                    || state.Field<std::string>(unit, transport, "mission") != "none"
                    || state.Field<bool>(unit, mission, "enabled") || !state.Field<Object>(unit, mission, "air_plan").empty())
                    continue;
                const auto home = state.Related(unit, Scenario::base);
                if (home.size() != 1 || state.Related(unit, Scenario::location) != home
                    || std::find(bases.begin(), bases.end(), home.front()) == bases.end()) continue;
                Deployment flight{actor, unit, home.front()};
                assembly_service::SelectionTrace trace;
                if (!state.ReadParts(flight, false, trace)
                    || !state.Predicate("dillen.force.movement::air_ready", state.Arguments(unit, {actor}))) continue;
                for (const auto target : bases)
                {
                    flight.distance = state.Distance(flight.origin, target);
                    if (flight.distance <= flight.speed + 1.0 || flight.distance > flight.speed * 2.5) continue;
                    flight.destination = target;
                    const auto args = state.Arguments(unit, {actor, target});
                    if (state.Predicate(move, args) && state.Predicate(rebase, args)
                        && state.Predicate(order, Order(flight, "air_superiority", 0))) return flight;
                }
            }
        }
        throw std::runtime_error("no eligible multi-hour flight between two real controlled airfields");
    }

    void Arrive(Entity unit, Entity target) const
    {
        for (int hour = 0; hour < 24 && At(unit) != target; ++hour)
        {
            Require(state.Field<std::string>(unit, movement, "status") == "moving"
                && state.Field<Reference>(unit, transport, "destination") == state.Reference(target)
                && !state.Field<Value::List>(unit, movement, "route").empty(),
                "flight interrupted: " + state.Field<std::string>(unit, mission, "reason"));
            state.AdvanceHour();
        }
        Require(At(unit) == target, "aircraft did not reach " + std::to_string(Source(target)));
    }

    void Home(const Deployment& flight) const
    {
        const auto unit = flight.unit;
        Arrive(unit, flight.destination);
        Require(state.Related(unit, Scenario::base) == Entities{flight.origin}
            && state.Field<bool>(unit, mission, "enabled")
            && state.Field<std::string>(unit, mission, "mode") == "return"
            && state.Field<std::string>(unit, mission, "phase") == "returning"
            && state.Field<Reference>(unit, mission, "issuer") == state.Reference(flight.country)
            && state.Field<Reference>(unit, movement, "actor") == state.Reference(flight.country)
            && state.Field<Object>(unit, mission, "air_plan").empty(),
            "no return route: " + state.Field<std::string>(unit, mission, "reason"));
        Arrive(unit, flight.origin);
        Require(!state.Field<bool>(unit, mission, "enabled")
            && state.Field<std::string>(unit, mission, "phase") == "completed"
            && state.Field<std::string>(unit, mission, "reason") == "at_base"
            && state.Field<std::string>(unit, transport, "mission") == "none"
            && state.Field<std::string>(unit, movement, "status") == "arrived"
            && state.Field<Value::List>(unit, movement, "route").empty()
            && state.Field<Value::List>(unit, movement, "remaining").empty(), "home not settled");
        for (const auto wing : state.Related(unit, parent, true))
            Require(At(wing) == flight.origin, "wing did not return");
    }

    void Return(const Countries& countries, const persistence::RuntimePersistenceService& storage) const
    {
        state.AdvanceHour();
        const auto flight = Select(countries);
        const auto unit = flight.unit;
        const auto args = state.Arguments(unit, {flight.country, flight.destination});
        std::cout << "ASSEMBLY_AIR_RETURN_FLIGHT unit=" << unit.value << " from=" << Source(flight.origin)
            << " to=" << Source(flight.destination) << std::endl;
        state.Apply(move, args);
        Require(!state.Field<bool>(unit, mission, "enabled") && state.Field<Object>(unit, mission, "air_plan").empty(),
            "ordinary flight unexpectedly has orders");
        Home(flight);
        const auto patrol = Order(flight, "air_superiority", 0);
        state.Predicate(order, patrol, true);
        state.Apply(order, patrol);
        Require(state.Field<std::string>(unit, mission, "phase") == "patrol"
            && state.Field<Object>(unit, mission, "air_plan").at("kind") == Value("air_superiority"),
            "scheduled patrol did not launch");
        state.AdvanceHour();
        Require(At(unit) != flight.destination && state.Field<std::string>(unit, movement, "status") == "moving"
            && state.Field<std::string>(unit, mission, "reason") == "return_after_leg"
            && state.Field<Object>(unit, mission, "air_plan").empty(), "expiry lost the original flight");
        Save pending;
        Require(static_cast<bool>(storage.Save(state.engine, pending)), "pending return save");
        Home(flight);
        const auto finished = state.engine.Query().Tick();
        Require(static_cast<bool>(storage.Load(state.engine, pending)), "pending return load");
        Home(flight);
        Require(state.engine.Query().Tick() == finished, "return time changed after reload");
        Require(static_cast<bool>(storage.Load(state.engine, pending)), "replacement branch load");
        state.Predicate(rebase, args, true);
        state.Apply(rebase, args);
        Arrive(unit, flight.destination);
        state.AdvanceHour();
        Require(At(unit) == flight.destination && state.Related(unit, Scenario::base) == Entities{flight.destination}
            && !state.Field<bool>(unit, mission, "enabled") && state.Field<std::string>(unit, transport, "mission") == "none"
            && state.Field<std::string>(unit, movement, "status") == "arrived", "old return superseded the new rebase");
    }

    Entity Formation(Entity owner, Integer source, const char* kind, const char* model) const
    {
        const auto type = kernel::StableStaticDefinitionTypeId("dillen.unit.definition");
        const auto definition = kernel::StableStaticDefinitionId(type, std::string("dillen.unit.") + model);
        const auto expected = Value(kernel::MakeStaticDefinitionReference(type, definition));
        for (const auto unit : state.Related(owner, "dillen.country.force_node"))
        {
            if (state.Field<std::string>(unit, node, "kind") != kind) continue;
            const auto sites = state.Related(unit, Scenario::location);
            if (sites.size() != 1 || Source(sites.front()) != source) continue;
            const auto parts = state.Related(unit, parent, true);
            if (parts.size() == 2 && std::all_of(parts.begin(), parts.end(), [&](Entity part) {
                const auto* value = state.Field<Object>(part, node, "values").get("type");
                return value && *value == expected;
            })) return unit;
        }
        throw std::runtime_error(std::string("missing original ENG pair: ") + model);
    }

    void Loaded(const Countries& countries) const
    {
        Require(Now() == ((1944 - 1) * 365 + 172) * 24, "loaded rebase needs 1944.6.22");
        const auto actor = countries.at("ENG");
        const auto plane = Formation(actor, 5875, "air", "transport_plane");
        const auto division = Formation(actor, 9441, "division", "gurkha_brigade");
        const auto home = At(plane);
        const auto original = At(division);
        Entity target{};
        for (const auto site : state.Related(actor, Scenario::control))
            if (Source(site) == 9545) target = site;
        Require(target.value && state.Built(home, "air_base") && state.Built(target, "air_base")
            && state.Related(plane, Scenario::base) == Entities{home}, "missing Calcutta/Imphal airfields");
        const auto rider = state.Arguments(division, {actor, plane});
        state.Predicate(embark, rider, false);
        auto members = state.Related(division, parent, true);
        members.push_back(division);
        kernel::WorldTransaction setup;
        const auto location = kernel::StableRelationTypeId(Scenario::location);
        for (const auto member : members)
        {
            const auto prior = state.Related(member, Scenario::location);
            Require(prior.empty() || prior == Entities{original}, "unexpected brigade position");
            if (!prior.empty()) setup.commands.push_back(kernel::WorldCommand::RemoveRelation(
                kernel::StableRelationId(location, member, original)));
            setup.commands.push_back(kernel::WorldCommand::AddRelation(location, member, home));
        }
        Require(static_cast<bool>(state.engine.ApplyImmediate(setup, state.engine.Query().Tick())), "Calcutta rendezvous");
        state.Predicate(embark, rider, true);
        state.Apply(embark, rider);
        const auto used = state.Field<Integer>(plane, transport, "used");
        Require(used > 0 && used <= state.Field<Integer>(plane, transport, "capacity"), "invalid occupied capacity");
        state.Predicate("dillen.force.missions::airlift_ready", state.Arguments(plane, {actor}), true);
        state.Predicate(rebase, state.Arguments(plane, {countries.at("JAP"), target}), false);
        state.Predicate(rebase, state.Arguments(plane, {actor, original}), false);
        state.Predicate(rebase, state.Arguments(plane, {actor, target}), true);
        const Deployment flight{actor, plane, home, target};
        state.Predicate(order, Order(flight, "air_superiority", 24), false);
        const auto request = Order(flight, "rebase", 24);
        state.Predicate(order, request, true);
        state.Apply(order, request);
        state.Predicate(unload, rider, false);
        for (int hour = 0; hour < 24 && At(plane) != target; ++hour)
        {
            Require(state.Field<std::string>(plane, transport, "mission") == "air_rebase"
                && state.Field<std::string>(plane, movement, "status") == "moving", "loaded rebase not moving");
            state.AdvanceHour();
            Require(state.Related(plane, Scenario::base) == Entities{target}
                && state.Related(division, passenger) == Entities{plane}
                && state.Field<Integer>(plane, transport, "used") == used, "premature discharge or lost rebase");
            for (const auto member : members)
                Require(At(member) == At(plane) && state.Field<std::string>(member, movement, "status") == "embarked",
                    "passenger not following rebase");
        }
        Require(At(plane) == target && state.Field<std::string>(plane, movement, "status") == "arrived",
            "loaded rebase did not reach Imphal");
        std::map<Entity, double> before;
        for (const auto wing : state.Related(plane, parent, true))
            before.emplace(wing, state.Field<double>(wing, Scenario::military, "organisation"));
        state.AdvanceHour();
        for (const auto& entry : before)
            Require(entry.second > 0.0 && std::abs(state.Field<double>(entry.first, Scenario::military, "organisation")
                - std::floor(entry.second * 500.0) / 1000.0) < 0.0011, "rebase organisation was not halved");
        Require(state.Field<std::string>(plane, transport, "mission") == "none"
            && state.Related(division, passenger) == Entities{plane} && state.Field<Integer>(plane, transport, "used") == used,
            "rebase must not drop the troops");
        const auto supply = state.Field<std::string>(division, "dillen.supply.unit", "arrival_status");
        state.Predicate(unload, state.Arguments(division, {countries.at("JAP"), plane}), false);
        state.Predicate(unload, rider, true);
        state.Apply(unload, rider);
        Require(state.Related(division, passenger).empty() && state.Related(plane, passenger, true).empty()
            && state.Field<Integer>(plane, transport, "used") == 0
            && state.Field<std::string>(division, "dillen.supply.unit", "arrival_status") == supply,
            "manual discharge changed supply or retained cargo");
        for (const auto member : members)
            Require(At(member) == target && state.Field<std::string>(member, movement, "status") == "idle",
                "passenger did not disembark at Imphal");
        state.Predicate(unload, rider, false);
    }
};

inline bool Run(host::StandaloneSession& session, const Countries& countries, std::uint64_t worldId,
    const Policy& policy, const Policy& commandPolicy, const Save& opening, bool loaded)
{
    const Scenario state{session.Runtime(), policy, commandPolicy};
    const persistence::RuntimePersistenceService storage;
    const Cases cases{state, Entity{worldId}};
    bool passed = false;
    const char* stage = "opening";
    try
    {
        Require(static_cast<bool>(storage.Load(state.engine, opening)), "opening load");
        state.CheckClock(cases.world);
        if (loaded)
        {
            stage = "loaded rebase";
            cases.Loaded(countries);
            Require(static_cast<bool>(storage.Load(state.engine, opening)), "reset after rebase");
        }
        stage = "head home";
        cases.Return(countries, storage);
        passed = true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_AIR_RETURN_FAILED " << stage << " " << error.what() << std::endl;
    }
    Save restored;
    if (!storage.Load(state.engine, opening) || !storage.Save(state.engine, restored) || restored != opening)
    {
        std::cerr << "ASSEMBLY_AIR_RETURN_RESTORE_FAILED" << std::endl;
        return false;
    }
    if (passed) std::cout << "ASSEMBLY_AIR_RETURN_OK head_home=ok expiry=ok replay=ok replacement=ok loaded="
        << (loaded ? "ok" : "not_requested") << std::endl;
    return passed;
}

inline bool CheckReturn(host::StandaloneSession& session, const Countries& countries, std::uint64_t worldId,
    const Policy& policy, const Policy& commandPolicy, const Save& opening)
{
    return Run(session, countries, worldId, policy, commandPolicy, opening, false);
}

inline bool Check(host::StandaloneSession& session, const Countries& countries, std::uint64_t worldId,
    const Policy& policy, const Policy& commandPolicy, const Save& opening)
{
    return Run(session, countries, worldId, policy, commandPolicy, opening, true);
}

}
