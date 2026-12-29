#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <map>
#include <stdexcept>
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

namespace dillen::tests::assembly_ai_sealift_board {

using assembly_service::Entity;
using assembly_service::Integer;
using assembly_service::Require;
using assembly_service::Scenario;
using assembly_service::Value;
using assembly_theatre_rebuild::Member;
using assembly_theatre_rebuild::Probe;
using List = Value::List;
using Object = Value::Object;
using Countries = std::map<std::string, Entity>;

inline constexpr auto Board = "dillen.ai.sealift::board";
inline constexpr auto Arrival = "dillen.ai.sealift::arrival";
inline constexpr auto Supply = "dillen.supply.province";
inline constexpr auto Node = "dillen.force.node";
inline constexpr auto Transport = "dillen.force.transport";
inline constexpr auto Movement = "dillen.force.movement";
inline constexpr auto Mission = "dillen.force.sea_air_mission";
inline constexpr auto Location = "dillen.force.location";
inline constexpr auto CarriedBy = "dillen.force.carried_by";
inline constexpr auto Force = "dillen.country.force_node";
inline constexpr auto Parent = "dillen.force.parent";
inline constexpr auto Reparent = "dillen.force.commands::reparent";
inline constexpr auto Clearance = "dillen.force.missions::ai_invasion_clearance";
inline constexpr auto Invasion = "dillen.force.missions::ai_invasion_order";
inline constexpr auto Approach = "dillen.force.missions::ai_invasion_approach";

inline void Policy(const kernel::FrozenRuntimeCatalog& catalog)
{
    for (const auto* name : {Board, Arrival, "dillen.force.transport::embark", "dillen.force.movement::move",
             "dillen.force.missions::naval_move", "dillen.force.sea_air_lifecycle::naval_transport",
             "dillen.force.missions::naval_order", Clearance, Invasion, Approach})
        Require(catalog.FindContextProgram(kernel::StableContextProgramId(name)) != nullptr, std::string("missing ") + name);
    const auto* definition = catalog.FindDefinition(kernel::StableMechanismDefinitionId(
        kernel::StableMechanismTypeId("dillen.ai.scheduler"), "dillen.ai.default"));
    Require(definition && definition->algorithm == kernel::StableAlgorithmId("dillen.ai.tick"), "missing AI tick");
    const auto* algorithm = catalog.FindAlgorithm(definition->algorithm, definition->algorithmVersion);
    const auto* scripts = catalog.Scripts();
    Require(algorithm && scripts, "unprepared sealift policy");
    const auto number = [](Integer value) { return Value(value); };
    const auto land = [&](const char* key, Integer weight, bool loaded, bool arrived) {
        return Value(Object{{"key", Value(key)}, {"kind", Value("division")}, {"site", number(1)},
            {"weight", number(weight)}, {"status", Value(loaded ? "embarked" : arrived ? "arrived" : "idle")}, {"order", Value("none")},
            {"mission", Value("none")}, {"route", Value(List{})}, {"cargo", Value(List{})},
            {"carrier", Value(loaded ? List{Value("ship")} : List{})}});
    };
    const auto invoke = [&](bool sailing, Integer waiting, bool hostile, List cargo, bool assigned = true,
                            const std::string& arriving = "scheduled", Integer destinationArea = 0) {
        const auto part = Value(Object{{"strength", Value(1.0)}, {"full", Value(1.0)}, {"organisation", Value(1.0)},
            {"most", Value(1.0)}, {"transport", Value(true)}});
        const auto ship = Value(Object{{"key", Value("fleet")}, {"kind", Value("navy")}, {"site", number(1)},
            {"status", Value("idle")}, {"order", Value("none")}, {"mission", Value("none")},
            {"route", Value(List{})}, {"carrier", Value(List{})}, {"cargo", Value(std::move(cargo))},
            {"capacity", number(6)}, {"parts", Value(List{part})}});
        auto second = land("second", waiting, false, arriving == "second");
        if (destinationArea)
        {
            auto& passenger = std::get<Object>(second.data);
            passenger["status"] = Value("moving");
            passenger["route"] = Value(List{Value(Object{{"id", number(1)}, {"area", number(7)}}),
                Value(Object{{"id", number(3)}, {"area", number(destinationArea)}})});
        }
        const Object members{{"ship", ship}, {"first", land("first", 4, sailing, arriving == "first")},
            {"second", std::move(second)}};
        const Object targets{{"first", number(assigned ? 2 : 3)}, {"second", number(assigned ? 2 : 3)}};
        const Object plan{{"embark", number(1)}, {"debark", number(2)}, {"port", number(1)},
            {"weight", number(4 + waiting)}, {"targets", Value(targets)}};
        const Value frame(Object{{"phase", Value(sailing ? "sail" : "board")}, {"hostile", Value(hostile)},
            {"embark_area", number(7)}, {"arriving", Value(arriving)}, {"plan", Value(plan)}, {"members", Value(members)}});
        runtime::AlgorithmExecutionBudget budget(algorithm->executionPolicy);
        const auto charge = [&](std::size_t work) {
            return work <= UINT32_MAX && budget.Consume(static_cast<std::uint32_t>(work));
        };
        Value result;
        std::string message;
        if (!scripts->Invoke("ai_sealift_board", frame, kernel::MechanismValueKind::List, charge, result, message))
            throw std::runtime_error(message);
        return std::get<List>(std::move(result.data));
    };
    const auto loading = invoke(false, 3, false, {});
    Require(loading.size() == 1 && Member<std::string>(std::get<Object>(loading.front().data), "unit") == "first"
        && Member<std::string>(std::get<Object>(loading.front().data), "carrier") == "ship", "unreserved passenger weight");
    Require(invoke(false, 2, false, {}).size() == 2, "exact capacity");
    const auto entered = invoke(false, 2, false, {}, true, "second");
    Require(entered.size() == 1 && Member<std::string>(std::get<Object>(entered.front().data), "unit") == "second",
        "arrival boarded other passengers");
    Require(invoke(false, 2, false, {}, true, "absent").empty(), "unknown arrival");
    Require(invoke(true, 3, false, {Value("first")}, true, "second").empty(), "unrelated fleet dispatched");
    Require(invoke(true, 2, false, {Value("first")}, true, "first").empty(), "ignored fitting arrival");
    for (const auto* source : {"first", "scheduled"})
    {
        Require(invoke(true, 2, false, {Value("first")}, true, source, 7).empty(), "ignored destination in embark area");
        Require(invoke(true, 2, false, {Value("first")}, true, source, 8).size() == 1, "waited for departing passenger");
        Require(invoke(true, 3, true, {Value("first")}, true, source, 7).empty(), "partial invasion with inbound unit");
    }
    Require(invoke(false, 2, false, {}, true, "scheduled", 7).size() == 1, "boarded away from designated port");
    Require(invoke(true, 3, false, {Value("first")}, true, "first").size() == 1, "arrival not dispatched");
    Require(invoke(false, 2, false, {}, false).empty(), "wrong debark");
    Require(invoke(true, 2, false, {Value("first")}).empty(), "departed without nearby fitting passenger");
    Require(invoke(true, 3, true, {Value("first")}).empty(), "partial invasion");
    Require(invoke(true, 3, false, {Value("unknown")}).empty(), "unassigned cargo");
    Require(invoke(true, 3, false, {Value("first"), Value("first")}).empty(), "duplicate cargo");
    const auto sailing = invoke(true, 3, false, {Value("first")});
    Require(sailing.size() == 1 && Member<std::string>(std::get<Object>(sailing.front().data), "kind") == "sail"
        && Member<std::string>(std::get<Object>(sailing.front().data), "unit") == "ship", "full transport did not depart");
}

struct Crossing
{
    Entity actor, head, fleet, passenger, embark, debark;
};

inline Crossing Select(const Scenario& state, const Countries& countries)
{
    const auto kind = [&](Entity unit) { return state.Field<std::string>(unit, Node, "kind"); };
    for (const auto& entry : countries)
    {
        const auto actor = entry.second;
        if (!state.Field<bool>(actor, "dillen.country.lifecycle", "active")) continue;
        std::vector<Entity> heads, ships;
        for (const auto unit : state.Related(actor, Force))
        {
            if (kind(unit) == "theatre" && state.Related(unit, Parent).empty()) heads.push_back(unit);
            if (kind(unit) == "navy" && state.Field<bool>(unit, Transport, "capacity_ready")
                && state.Field<double>(unit, Transport, "effective_capacity") >= 1.0
                && state.Related(unit, CarriedBy, true).empty()) ships.push_back(unit);
        }
        if (heads.empty() || ships.empty()) continue;
        for (const auto fleet : ships)
        {
            const auto sites = state.Related(fleet, Location);
            if (sites.size() != 1 || !state.Built(sites.front(), "naval_base")
                || state.Field<std::string>(fleet, Transport, "mission") != "none"
                || state.Field<bool>(fleet, Mission, "enabled")) continue;
            const auto embark = sites.front();
            if (!state.Predicate("dillen.force.movement::naval_station", state.Arguments(embark, {actor}))
                || !state.Predicate("dillen.force.movement::fleet_ready", state.Arguments(fleet, {actor}))) continue;
            for (const auto passenger : state.Related(embark, Location, true))
            {
                if (kind(passenger) != "division" || state.Related(passenger, Force, true) != std::vector<Entity>{actor}
                    || state.Field<double>(passenger, Transport, "effective_weight") < 1.0
                    || !state.Predicate("dillen.force.transport::embark", state.Arguments(passenger, {actor, fleet}))) continue;
                for (const auto head : heads)
                {
                    if (!state.Predicate(Reparent, state.Arguments(fleet, {actor, head}))
                        || !state.Predicate(Reparent, state.Arguments(passenger, {actor, head}))) continue;
                    std::vector<Entity> ports;
                    for (const auto port : state.Related(actor, "dillen.country.controls_region"))
                        if (port != embark && state.Built(port, "naval_base")
                            && state.Field<bool>(embark, Supply, "supply_area_known")
                            && state.Field<bool>(port, Supply, "supply_area_known")
                            && state.Field<kernel::MechanismReference>(port, Supply, "supply_area")
                                != state.Field<kernel::MechanismReference>(embark, Supply, "supply_area"))
                            ports.push_back(port);
                    std::stable_sort(ports.begin(), ports.end(), [&](Entity left, Entity right) {
                        return state.Distance(embark, left) < state.Distance(embark, right);
                    });
                    for (const auto debark : ports)
                        if (state.Predicate("dillen.force.movement::naval_station", state.Arguments(debark, {actor}))
                            && state.Predicate("dillen.force.missions::naval_move", state.Arguments(fleet, {actor, debark})))
                            return {actor, head, fleet, passenger, embark, debark};
                }
            }
        }
    }
    throw std::runtime_error("opening has no co-located land and sea transport pair with a reachable port");
}

inline bool Check(host::StandaloneSession& session, const Countries& countries, std::uint64_t worldId,
    const kernel::AlgorithmExecutionPolicy& policy, const kernel::AlgorithmExecutionPolicy& commandPolicy,
    const std::vector<std::uint8_t>& opening)
{
    const char* stage = "policy";
    try
    {
        Policy(session.Runtime().Catalog());
        stage = "opening";
        const auto revision = session.Runtime().Query().Revision();
        world::AuthoritativeWorld branch;
        runtime::KernelRuntime sandbox(branch, session.Runtime().Catalog(), runtime::WorldEventRetention::DispatchOnly);
        const Scenario state{sandbox, policy, commandPolicy};
        const Entity world{worldId};
        const Probe probe{session, sandbox, world, policy, commandPolicy};
        const persistence::RuntimePersistenceService storage;
        const auto loaded = storage.Load(sandbox, opening);
        Require(static_cast<bool>(loaded), "load " + loaded.message);
        const auto [actor, head, fleet, passenger, embark, debark] = Select(state, countries);
        const auto other = std::find_if(countries.begin(), countries.end(), [&](const auto& entry) {
            return entry.second != actor && state.Field<bool>(entry.second, "dillen.country.lifecycle", "active");
        });
        Require(other != countries.end(), "missing player");
        const auto player = other->second;
        probe.Apply("dillen.ai.session::initialize", world, {player});
        Require(state.Field<bool>(actor, "dillen.country.control", "ai"), "AI ownership not initialized");
        probe.Apply("dillen.force.theatre::reorganise", actor, {});
        const auto put = [&](Entity entity, const char* component, const char* field, Value value) {
            const auto type = kernel::StableComponentTypeId(component);
            const auto slot = sandbox.Catalog().ResolveComponentFieldSlot(type, 1, field);
            Require(slot.has_value(), std::string(component) + "." + field);
            kernel::WorldTransaction setup;
            setup.commands.push_back(kernel::WorldCommand::SetComponentField(entity, type, *slot, std::move(value)));
            Require(static_cast<bool>(sandbox.ApplyImmediate(setup, sandbox.Query().Tick())), "fixture field");
        };
        stage = "command chain";
        if (state.Related(fleet, Parent) != std::vector<Entity>{head})
            probe.Apply(Reparent, fleet, {actor, head});
        const auto previous = state.Related(passenger, Parent);
        if (!previous.empty())
            probe.Apply("dillen.force.commands::detach", passenger, {actor, previous.front()});
        Require(state.Related(passenger, Parent).empty(), "detachment");
        const auto referenceKey = [&](Entity entity) {
            const auto reference = state.Reference(entity);
            return std::to_string(static_cast<unsigned>(reference.kind)) + ":" + std::to_string(reference.type)
                + ":" + std::to_string(reference.value);
        };
        const auto id = referenceKey(passenger);
        const auto key = state.Field<std::string>(passenger, Node, "key");
        const auto weight = static_cast<Integer>(std::floor(state.Field<double>(passenger, Transport, "effective_weight")));
        const auto from = probe.Source(embark), to = probe.Source(debark);
        const auto board = [&] { return probe.Apply(Board, head, {actor, world}); };
        auto values = probe.Values(head);
        Object plan;
        if (values.get("plan")) plan = Member<Object>(values, "plan");
        plan["active"] = Value(true);
        values["plan"] = Value(plan);
        put(head, Node, "values", Value(values));
        Require(board().effects.commands.empty(), "absent plan");
        Object lift{{"port", Value(from)}, {"weight", Value(weight)}, {"embark", Value(from)}, {"debark", Value(to)},
            {"targets", Value(Object{})}};
        values["sealift_plan"] = Value(lift);
        put(head, Node, "values", Value(values));
        Require(board().effects.commands.empty(), "empty targets");
        lift["targets"] = Value(Object{{id, Value(to)}});
        values["sealift_plan"] = Value(lift);
        values["agent_commitment"] = Value(Object{{"held", Value(Object{{key, Value(true)}})}});
        put(head, Node, "values", Value(values));
        Require(board().effects.commands.empty() && state.Related(passenger, CarriedBy).empty(), "detached passenger");
        probe.Apply(Reparent, passenger, {actor, head});
        Require(state.Related(passenger, Parent) == std::vector<Entity>{head}
            && state.Related(fleet, Parent) == std::vector<Entity>{head}, "failed to attach actual forces");
        stage = "authority";
        put(world, "dillen.ai.session", "player", Value(state.Reference(actor)));
        Require(board().effects.commands.empty(), "session player bypass");
        put(world, "dillen.ai.session", "player", Value(state.Reference(player)));
        put(actor, "dillen.country.control", "ai", Value(false));
        Require(board().effects.commands.empty(), "manual control bypass");
        put(actor, "dillen.country.control", "ai", Value(true));
        Require(probe.Apply(Board, head, {player, world}).effects.commands.empty(), "wrong actor");
        Require(state.Related(passenger, CarriedBy).empty()
            && state.Predicate("dillen.force.transport::embark", state.Arguments(passenger, {actor, fleet})),
            "passenger not ready for genuine embarkation");
        stage = "port arrival";
        const auto arrival = [&] { return probe.Apply(Arrival, passenger, {actor, world}); };
        Require(arrival().effects.commands.empty(), "idle unit treated as arrival");
        std::vector<std::uint8_t> beforeEntry;
        const auto saved = storage.Save(sandbox, beforeEntry);
        Require(static_cast<bool>(saved), "save before arrival " + saved.message);
        stage = "invasion authorization";
        const auto fleetId = referenceKey(fleet);
        const auto target = state.Arguments(fleet, {actor, debark});
        auto invasion = target;
        invasion.inputs = {{"request", Value(Object{{"kind", Value("invasion")}, {"province", Value(to)},
            {"targets", Value(List{Value(to)})}, {"stance", Value(Integer{0})}})}};
        const Object operation{{"objective", Value(to)}, {"embark", Value(from)},
            {"fleets", Value(List{Value(fleetId)})}, {"land", Value(List{Value(id)})}};
        put(actor, "dillen.country.ai", "invasion", Value(Object{{"active", Value(true)},
            {"taken", Value(Object{{fleetId, Value(true)}})}, {"plans", Value(List{Value(operation)})}}));
        const Value order(Object{{"action", Value("invasion")}, {"unit", Value(fleetId)}, {"target", Value(to)}});
        put(actor, "dillen.country.ai", "invasion_orders", Value(List{order}));
        state.Predicate(Clearance, target, false);
        state.Apply("dillen.force.transport::embark", state.Arguments(passenger, {actor, fleet}));
        state.Predicate(Clearance, target, true);
        state.Predicate(Clearance, state.Arguments(fleet, {actor, embark}), false);
        put(actor, "dillen.country.ai", "invasion_orders", Value(List{}));
        state.Predicate(Clearance, target, false);
        state.Predicate(Invasion, invasion, false);
        put(actor, "dillen.country.ai", "invasion_orders", Value(List{order}));
        put(world, "dillen.ai.session", "player", Value(state.Reference(actor)));
        state.Predicate(Clearance, target, false);
        put(world, "dillen.ai.session", "player", Value(state.Reference(player)));
        state.Predicate(Invasion, invasion, true);
        state.Apply(Invasion, invasion);
        Require(state.Field<std::string>(fleet, Mission, "mode") == "invasion"
            && state.Field<bool>(fleet, Mission, "enabled") && state.Related(passenger, CarriedBy) == std::vector<Entity>{fleet},
            "invasion order did not retain the passenger and activate the fleet");
        Require(static_cast<bool>(storage.Load(sandbox, beforeEntry)), "restore before port arrival");
        stage = "port arrival";
        put(passenger, Movement, "status", Value("arrived"));
        put(world, "dillen.ai.session", "player", Value(state.Reference(actor)));
        Require(arrival().effects.commands.empty(), "player auto-boarded");
        put(world, "dillen.ai.session", "player", Value(state.Reference(player)));
        const auto landingArea = state.Field<kernel::MechanismReference>(debark, Supply, "supply_area");
        put(debark, Supply, "supply_area", Value(state.Field<kernel::MechanismReference>(embark, Supply, "supply_area")));
        Require(arrival().effects.commands.empty() && board().effects.commands.empty(), "stale same-area transport");
        put(debark, Supply, "supply_area", Value(landingArea));
        Require(!arrival().effects.commands.empty(), "arrival did not load");
        const auto onEntry = state.Related(passenger, CarriedBy);
        Require(onEntry.size() == 1 && state.Field<std::string>(passenger, Movement, "status") == "embarked"
            && state.Field<std::string>(onEntry.front(), Mission, "mode") == "naval_transport"
            && state.Field<std::string>(onEntry.front(), Movement, "status") == "moving", "entry transport");
        Require(arrival().effects.commands.empty(), "arrival boarded twice");
        const auto restored = storage.Load(sandbox, beforeEntry);
        Require(static_cast<bool>(restored), "restore before arrival " + restored.message);
        stage = "hourly march to port";
        const auto origin = [&] {
            for (const bool incoming : {false, true})
                for (const auto neighbor : state.Related(embark, "dillen.map.borders", incoming))
                    if (neighbor != embark && state.Related(neighbor, Scenario::control, true) == std::vector<Entity>{actor})
                        return neighbor;
            throw std::runtime_error("embarkation site has no controlled neighbor");
        }();
        const auto locations = kernel::StableRelationTypeId(Location);
        kernel::WorldTransaction relocation;
        auto formation = state.Related(passenger, Parent, true);
        formation.push_back(passenger);
        for (const auto piece : formation)
        {
            const auto& current = sandbox.Query().Relations().Outgoing(locations, piece);
            if (current.empty()) continue;
            Require(current.size() == 1, "formation on multiple sites");
            relocation.commands.push_back(kernel::WorldCommand::RemoveRelation(current.front()));
            relocation.commands.push_back(kernel::WorldCommand::AddRelation(locations, piece, origin));
        }
        Require(static_cast<bool>(sandbox.ApplyImmediate(relocation, sandbox.Query().Tick())), "march setup");
        probe.Apply("dillen.force.movement::move", passenger, {actor, embark});
        Require(state.Field<std::string>(passenger, Movement, "status") == "moving"
            && arrival().effects.commands.empty(), "premature boarding");
        const auto& route = state.Field<List>(passenger, Movement, "route");
        Require(route.size() == 1, "expected one final leg to port");
        const auto length = Member<double>(std::get<Object>(route.front().data), "length");
        const auto speed = state.Field<double>(passenger, Movement, "speed");
        Require(length > 0.0 && speed > 0.0, "invalid last march");
        put(passenger, Movement, "progress", Value(std::max(0.0, length - 0.5 * speed)));
        state.AdvanceHour();
        Require(state.Related(passenger, CarriedBy) == onEntry
            && state.Field<std::string>(passenger, Movement, "status") == "embarked"
            && state.Field<std::string>(onEntry.front(), Mission, "mode") == "naval_transport",
            "hourly arrival did not board: " + state.Field<std::string>(passenger, Movement, "status"));
        stage = "port discharge";
        const auto ship = onEntry.front();
        const auto legs = state.Field<List>(ship, Movement, "route").size();
        Require(legs && state.Field<kernel::MechanismReference>(passenger, Movement, "previous")
            == state.Reference(origin), "sea route or previous land province missing");
        const bool sharedPool = state.Field<bool>(origin, Supply, "capital_alias");
        const auto account = sharedPool
            ? Entity{state.Field<kernel::MechanismReference>(origin, Supply, "pool_country").value} : origin;
        const auto inventory = sharedPool ? "dillen.country.stockpiles" : Supply;
        auto stores = state.Field<Object>(account, inventory, "amounts");
        constexpr double available = 0.01;
        stores["supplies"] = Value(available);
        put(account, inventory, "amounts", Value(std::move(stores)));
        Require(Member<double>(state.Field<Object>(account, inventory, "amounts"), "supplies") == available
            && Member<double>(state.Field<Object>(passenger, "dillen.supply.unit", "demand"), "supplies") > 0.0,
            "expected scarce supplies and a passenger with demand");
        Entity sea{};
        double beforeRelease = 0.0;
        for (std::size_t step = 0; step < legs && !state.Related(passenger, CarriedBy).empty(); ++step)
        {
            const auto& remaining = state.Field<List>(ship, Movement, "route");
            Require(!remaining.empty(), "route ended with a passenger still aboard");
            const auto leg = Member<double>(std::get<Object>(remaining.front().data), "length");
            if (remaining.size() == 1)
            {
                sea = state.Related(ship, Location).at(0);
                beforeRelease = Member<double>(state.Field<Object>(sea, Supply, "amounts"), "supplies");
            }
            put(ship, Movement, "progress", Value(std::max(0.0, leg - 0.01)));
            state.AdvanceHour();
        }
        Require(state.Related(passenger, Location) == std::vector<Entity>{debark}
            && state.Related(passenger, CarriedBy).empty()
            && state.Related(passenger, "dillen.force.arrival_carrier").empty()
            && !state.Field<bool>(passenger, Transport, "arrival_pending")
            && state.Field<Integer>(ship, Transport, "used") == 0,
            "fleet arrival did not resolve its passenger: ship=" + state.Field<std::string>(ship, Movement, "status")
                + " phase=" + state.Field<std::string>(ship, Mission, "phase")
                + " steps=" + std::to_string(state.Field<Integer>(ship, Movement, "steps"))
                + " remaining=" + std::to_string(state.Field<List>(ship, Movement, "route").size())
                + " aboard=" + std::to_string(state.Related(passenger, CarriedBy).size())
                + " pending=" + std::to_string(state.Field<bool>(passenger, Transport, "arrival_pending"))
                + " receipt=" + state.Field<std::string>(passenger, "dillen.supply.unit", "arrival_status"));
        const auto& delivery = state.Field<Object>(passenger, "dillen.supply.unit", "carried");
        Require(Member<double>(Member<Object>(delivery, "discharged"), "supplies") == available
            && Member<double>(delivery, "supplies") == 0.0
            && sea.value && std::abs(Member<double>(state.Field<Object>(sea, Supply, "amounts"), "supplies")
                - beforeRelease - available) < 1e-6
            && Member<double>(state.Field<Object>(account, inventory, "amounts"), "supplies") == 0.0,
            "unexpected sea and port balances, sea="
                + std::to_string(Member<double>(Member<Object>(delivery, "discharged"), "supplies"))
                + " port=" + std::to_string(Member<double>(delivery, "supplies"))
                + " remaining=" + std::to_string(Member<double>(state.Field<Object>(account, inventory, "amounts"), "supplies"))
                + " previous=" + std::to_string(state.Field<kernel::MechanismReference>(passenger, Movement, "previous").value)
                + " origin=" + std::to_string(origin.value) + " account=" + std::to_string(account.value)
                + " receipt=" + state.Field<std::string>(passenger, "dillen.supply.unit", "arrival_status"));
        Require(static_cast<bool>(storage.Load(sandbox, beforeEntry)), "restore after hourly arrival");
        stage = "embark and sail";
        Require(!board().effects.commands.empty(), "no board effects");
        const auto transports = state.Related(passenger, CarriedBy);
        Require(transports.size() == 1 && state.Field<std::string>(passenger, Movement, "status") == "embarked",
            "passenger not embarked");
        const auto actual = transports.front();
        Require(onEntry.front() == actual, "arrival and scheduled transport diverged");
        Require(state.Related(actual, Force, true) == std::vector<Entity>{actor}
            && state.Related(actual, CarriedBy, true) == std::vector<Entity>{passenger}
            && state.Field<Integer>(passenger, Transport, "weight") == weight
            && state.Field<Integer>(actual, Transport, "used") == weight
            && state.Field<Integer>(actual, Transport, "capacity") >= weight, "invalid carrier or ledger");
        Require(state.Field<bool>(actual, Mission, "enabled")
            && state.Field<std::string>(actual, Mission, "mode") == "naval_transport"
            && state.Field<std::string>(actual, Mission, "phase") == "outbound"
            && state.Field<kernel::MechanismReference>(actual, Mission, "outbound") == state.Reference(debark)
            && state.Field<std::string>(actual, Movement, "status") == "moving", "missing outbound lifecycle");
        Require(state.Related(passenger, Location) == std::vector<Entity>{embark}
            && state.Related(actual, Location) == std::vector<Entity>{embark}, "position changed during dispatch");
        const auto& after = probe.Values(head);
        Require(Member<Object>(after, "sealift_plan") == lift
            && !Member<Object>(Member<Object>(after, "agent_commitment"), "held").get(key), "held mark or plan changed");
        Require(board().effects.commands.empty(), "reissued a moving transport");
        Require(session.Runtime().Query().Revision() == revision, "modified original world");
        std::cout << "ASSEMBLY_AI_SEALIFT_BOARD from=" << from << " to=" << to << " load=" << weight
            << " carrier=" << actual.value << " arrival=ok hourly=ok same_area=denied discharge=ok" << std::endl;
        return true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_AI_SEALIFT_BOARD_FAILED " << stage << " " << error.what() << std::endl;
        return false;
    }
}

}
