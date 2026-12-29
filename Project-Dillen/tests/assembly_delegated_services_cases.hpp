#pragma once

#include <algorithm>
#include <cstdint>
#include <exception>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>
#include "assembly_delegated_cases.hpp"
#include "assembly_service_movement_acceptance.hpp"

namespace dillen::tests::assembly_delegated_services {

using assembly_automation::CheckPlan;
using assembly_automation::Entity;
using assembly_automation::Integer;
using assembly_automation::List;
using assembly_automation::Object;
using assembly_automation::Plan;
using assembly_automation::Province;
using assembly_automation::Require;
using assembly_automation::Save;
using assembly_automation::Scenario;
using assembly_automation::Toggle;
using assembly_automation::Value;
using assembly_automation::Values;
using assembly_delegated::CheckAdopted;
using assembly_delegated::Hour;
using assembly_delegated::Now;
using Service = assembly_service::Scenario;
using Reference = kernel::MechanismReference;

struct Command
{
    Entity headquarters;
    Entity aircraft;
    Entity fleet;
    Entity port;
};

struct Cases
{
    const Scenario& state;
    const Service& service;
    static constexpr auto Air = "dillen.ai.maintenance::delegated";
    static constexpr auto Fleet = "dillen.ai.naval_control::delegated";
    static constexpr auto Rebase = "dillen.force.missions::air_rebase";
    static constexpr auto Return = "dillen.force.sea_air_lifecycle::return_to_base";
    static constexpr auto Forces = "dillen.country.force_node";

    using Orders = std::pair<std::vector<std::vector<Value>>, std::vector<std::vector<Entity>>>;
    using Roster = std::vector<std::pair<Entity, Orders>>;

    Orders Read(Entity unit) const
    {
        Orders orders;
        for (const auto* component : {Service::movement, Service::transport, Service::mission})
        {
            const auto* record = service.engine.Query().Components().Find(unit, kernel::StableComponentTypeId(component));
            Require(record != nullptr, std::string(component) + " missing on " + std::to_string(unit.value));
            orders.first.push_back(record->values.Read());
        }
        for (const auto* relation : {Scenario::parent, Scenario::location, Service::base, "dillen.force.carried_by",
                "dillen.force.join_partner", "dillen.force.shadow_target"})
            orders.second.push_back(state.Related(unit, relation));
        orders.second.push_back(state.Related(unit, Scenario::parent, true));
        orders.second.push_back(state.Related(unit, "dillen.world.regroup", true));
        return orders;
    }

    Roster Snapshot() const
    {
        Roster roster;
        for (const auto unit : state.Related(state.country, Forces))
        {
            const auto& kind = state.Field<std::string>(unit, Scenario::node, "kind");
            if (kind == "navy" || kind == "air") roster.emplace_back(unit, Read(unit));
        }
        return roster;
    }

    void Unchanged(const Roster& before, const Command* dispatched = nullptr) const
    {
        for (const auto& [unit, orders] : before)
        {
            if (dispatched && (unit == dispatched->aircraft || unit == dispatched->fleet)) continue;
            Require(Read(unit) == orders, "unauthorized service change on " + std::to_string(unit.value));
        }
    }

    void Reject(const char* name, const runtime::SemanticEffectArguments& arguments) const
    {
        Require(!state.Eligible(name, arguments), std::string(name) + " unexpectedly eligible");
        auto& engine = service.engine;
        const auto revision = engine.Query().Revision();
        const auto result = engine.ApplyContextProgram(kernel::StableContextProgramId(name), std::nullopt,
            arguments, engine.Query().Tick(), state.commandPolicy);
        Require(result.status == runtime::SemanticTransactionStatus::PreconditionRejected
            && result.precondition.outcome == kernel::AlgorithmSemanticPredicateOutcome::NoMatch
            && engine.Query().Revision() == revision, std::string(name) + " not rejected atomically");
    }

    void CheckAccess(Entity other) const
    {
        const auto player = state.Arguments(state.country, {});
        const auto foreign = state.Arguments(other, {});
        Require(!state.Field<bool>(state.country, "dillen.country.control", "ai")
            && state.Field<bool>(other, "dillen.country.control", "ai"), "wrong country control");
        for (const auto* command : {"dillen.ai.maintenance::air", "dillen.ai.naval_control::fleet"})
        {
            Require(state.Eligible(command, foreign), std::string(command) + " lost normal AI eligibility");
            Reject(command, player);
        }
        for (const auto* command : {Air, Fleet})
        {
            Require(state.Eligible(command, player), std::string(command) + " lost player eligibility");
            Reject(command, foreign);
        }
        Reject(Hour, state.Arguments(other, {state.world}));
    }

    void ProbeInactive(const Roster& before, Entity head) const
    {
        auto& engine = service.engine;
        for (const auto* command : {Air, Fleet})
        {
            const auto result = engine.ApplyContextProgram(kernel::StableContextProgramId(command), std::nullopt,
                state.Arguments(state.country, {}), engine.Query().Tick(), state.commandPolicy);
            Require(static_cast<bool>(result), std::string(command) + " empty pass: "
                + result.precondition.message + " " + result.effects.message);
            Unchanged(before);
        }
        Require(!Values(state, head).count("air_intelligence"), "air briefing without an adopted command");
    }

    Entity Find(const char* kind, Integer province) const
    {
        Entity found{};
        for (const auto unit : state.Related(state.country, Forces))
        {
            const auto& branch = state.Field<std::string>(unit, Scenario::node, "kind");
            if (branch != kind || state.Related(unit, Scenario::location) != std::vector<Entity>{Province(province)})
                continue;
            if (branch == "navy" && !service.SurfaceFleet(unit)) continue;
            Require(!found.value, std::string("ambiguous ") + kind + " at " + std::to_string(province));
            found = unit;
        }
        Require(found.value != 0, std::string("missing ") + kind + " at " + std::to_string(province));
        return found;
    }

    Command Assemble(Integer headquarters, Integer airfield, Integer port) const
    {
        const Command group{Find("corps", headquarters), Find("air", airfield), Find("navy", port), Province(port)};
        for (const auto unit : {group.aircraft, group.fleet})
        {
            Require(state.One(unit, Forces, true) == state.country
                && state.One(unit, Service::base) == state.One(unit, Scenario::location)
                && !state.Related(unit, Scenario::parent, true).empty()
                && !state.Field<bool>(unit, Service::mission, "enabled"), "invalid opening formation");
            const auto parents = state.Related(unit, Scenario::parent);
            if (parents != std::vector<Entity>{group.headquarters})
            {
                const auto* change = parents.empty() ? "dillen.force.commands::attach" : "dillen.force.commands::reparent";
                service.Apply(change, state.Arguments(unit, {state.country, group.headquarters}));
            }
            Require(state.One(unit, Scenario::parent) == group.headquarters, "service unit not attached to its corps");
        }
        return group;
    }

    void Sail(const Command& group) const
    {
        constexpr auto move = "dillen.force.missions::naval_move";
        for (const auto sea : state.Related(group.port, "dillen.map.port_sea"))
        {
            const auto args = state.Arguments(group.fleet, {state.country, sea});
            if (!state.Eligible(move, args)) continue;
            service.Apply(move, args);
            Require(state.Field<std::string>(group.fleet, Service::movement, "status") == "moving"
                && state.Field<std::string>(group.fleet, Service::transport, "mission") == "naval_move",
                "fleet did not leave port");
            return;
        }
        Require(false, "no legal sea exit from " + std::to_string(group.port.value));
    }

    void Ready(const Command& group) const
    {
        const auto destination = state.One(group.headquarters, Scenario::location);
        Require(state.One(group.fleet, Scenario::parent) == group.headquarters
            && state.One(group.aircraft, Scenario::parent) == group.headquarters, "service chain changed");
        Require(state.One(group.fleet, Service::base) == group.port
            && state.Field<Integer>(state.One(group.fleet, Scenario::location), Service::geography, "is_sea") == 1
            && state.Field<std::string>(group.fleet, Service::movement, "status") == "arrived"
            && state.Field<std::string>(group.fleet, Service::transport, "mission") == "none"
            && !state.Field<bool>(group.fleet, Service::mission, "enabled")
            && state.Eligible(Return, state.Arguments(group.fleet, {state.country})), "fleet not legally recallable at sea");
        Require(state.One(group.aircraft, Service::base) != destination
            && state.Field<std::string>(group.aircraft, Service::movement, "status") == "idle"
            && state.Field<Object>(group.aircraft, Service::mission, "air_plan").empty()
            && state.Eligible(Rebase, state.Arguments(group.aircraft, {state.country, destination})),
            "air group not eligible for a real change of base");
    }

    void At(Integer hour) const
    {
        auto& engine = service.engine;
        const auto delta = hour - Now(state);
        Require(delta >= 0, "clock regression");
        if (delta == 0) return;
        Require(engine.ApplyImmediate(kernel::WorldTransaction{}, engine.Query().Tick() + static_cast<std::uint64_t>(delta))
            && Now(state) == hour, "could not advance the isolated command clock");
    }

    void Dispatch() const
    {
        const auto args = state.Arguments(state.country, {state.world});
        Require(state.Eligible(Hour, args), "automatic command hour unavailable");
        service.Apply(Hour, args);
        Require(state.Field<Integer>(state.country, "dillen.country.ai", "delegation_hour") == Now(state)
            && !state.Eligible(Hour, args), "delegated hour not consumed exactly once");
    }

    void Act(const Command& active, const Command& inactive, const Roster& before, Integer due) const
    {
        At(due);
        Ready(active);
        Ready(inactive);
        Dispatch();
        CheckAdopted(state, active.headquarters, due - 1);
        Unchanged(before, &active);
        Require(!Values(state, inactive.headquarters).count("air_intelligence"), "unassigned corps received a briefing");
        const auto& head = Values(state, active.headquarters);
        Require(head.count("air_intelligence") && head.count("agent_commitment")
            && std::get<Object>(head.at("agent_commitment").data).at("hour") == Value(due), "missing hourly agent pass");
        const auto routed = [&](Entity unit, Entity target, const char* mission) {
            return state.Field<std::string>(unit, Service::movement, "status") == "moving"
                && state.Field<std::string>(unit, Service::transport, "mission") == mission
                && state.Field<Reference>(unit, Service::movement, "actor") == service.Reference(state.country)
                && state.Field<Reference>(unit, Service::transport, "destination") == service.Reference(target)
                && !state.Field<List>(unit, Service::movement, "route").empty()
                && state.One(unit, Scenario::parent) == active.headquarters;
        };
        const bool returned = state.Field<bool>(active.fleet, Service::mission, "enabled")
            && state.Field<std::string>(active.fleet, Service::mission, "mode") == "return"
            && state.Field<std::string>(active.fleet, Service::mission, "phase") == "returning"
            && state.Field<Reference>(active.fleet, Service::mission, "issuer") == service.Reference(state.country)
            && routed(active.fleet, active.port, "naval_move");
        bool rebased = false;
        if (state.Field<std::string>(active.aircraft, Service::transport, "mission") == "air_rebase")
        {
            const Entity target{state.Field<Reference>(active.aircraft, Service::transport, "destination").value};
            const auto& briefing = std::get<Object>(head.at("air_intelligence").data);
            const auto& stations = std::get<List>(briefing.at("stations").data);
            const auto source = state.Field<Integer>(target, Service::geography, "source_id");
            rebased = routed(active.aircraft, target, "air_rebase")
                && target != state.One(active.aircraft, Scenario::location)
                && state.Eligible("dillen.force.movement::air_rebase_site", state.Arguments(target, {state.country}))
                && std::any_of(stations.begin(), stations.end(), [&](const Value& station) {
                    return std::get<Object>(station.data).at("id") == Value(source);
                });
        }
        Require(returned && rebased, "full pass: fleet=" + std::to_string(active.fleet.value)
            + (returned ? " returning" : " not returning") + " aircraft=" + std::to_string(active.aircraft.value)
            + (rebased ? " rebasing" : " not rebasing"));
        for (const auto unit : {active.aircraft, active.fleet})
            Require(state.Field<Object>(unit, Service::mission, "regroup").empty()
                && state.Related(unit, "dillen.world.regroup", true).empty()
                && state.Related(unit, "dillen.force.join_partner").empty(), "service order reserved a regroup");
    }
};

template<class SelectQueries>
inline bool Check(host::StandaloneSession& session, const std::map<std::string, Entity>& countries,
    std::uint64_t worldId, const presentation::GuiAssetCatalog&, const presentation::LocalisationCsvCatalog&,
    const adapter::GuiCommandRouter&, const kernel::AlgorithmExecutionPolicy& policy,
    const kernel::AlgorithmExecutionPolicy& commandPolicy, const Save& opening, const SelectQueries&,
    const std::shared_ptr<const presentation::gui::GuiConditions>&)
{
    const persistence::RuntimePersistenceService storage;
    auto& engine = session.Runtime();
    const char* stage = "opening";
    bool passed = false;
    try
    {
        Require(static_cast<bool>(storage.Load(engine, opening)), "opening unavailable");
        const auto actor = countries.at("GER"), other = countries.at("FRA");
        const Scenario state{session, actor, Entity{worldId}, policy, commandPolicy};
        const Service service{engine, policy, commandPolicy};
        const Cases cases{state, service};
        const auto hour = state.Arguments(actor, {state.world});
        service.CheckClock(state.world);
        for (const auto* command : {Cases::Air, Cases::Fleet}) cases.Reject(command, state.Arguments(actor, {}));
        state.StartPlayer();
        stage = "German service chains";
        const auto berlin = cases.Assemble(1861, 2153, 1570);
        const auto breslau = cases.Assemble(2153, 2145, 1527);
        cases.Reject(Toggle, state.Arguments(berlin.headquarters, {other}));
        cases.Reject(Toggle, state.Arguments(berlin.aircraft, {actor}));
        cases.Reject(Toggle, state.Arguments(berlin.fleet, {actor}));
        cases.Reject(Hour, hour);

        stage = "real naval departures";
        cases.Sail(berlin);
        cases.Sail(breslau);
        for (unsigned elapsed = 0; elapsed < 24; ++elapsed)
        {
            if (state.Field<std::string>(berlin.fleet, Service::movement, "status") == "arrived"
                && state.Field<std::string>(breslau.fleet, Service::movement, "status") == "arrived") break;
            service.AdvanceHour();
        }
        cases.Ready(berlin);
        cases.Ready(breslau);
        const auto now = Now(state);
        const auto offset = state.Field<Integer>(actor, "dillen.country.ai", "offset");
        Require(offset >= 0 && offset < 24 && state.Related(actor, "dillen.war.attacker", true).empty()
            && state.Related(actor, "dillen.war.defender", true).empty(), "expected a peacetime daily service pass");
        const auto due = now + 1 + ((offset + 7 - (now + 1) % 24 + 24) % 24);
        cases.At(due - 1);
        Save prepared;
        Require(static_cast<bool>(storage.Save(engine, prepared)), "cannot save ready fleets");
        const auto before = cases.Snapshot();
        Require(before.size() >= 4, "incomplete service roster");
        const auto reload = [&] {
            Require(storage.Load(engine, prepared) && Now(state) == due - 1, "cannot restore pre-pass hour");
            cases.Unchanged(before);
        };
        const auto toggle = [&](const Command& group, bool active) {
            service.Apply(Toggle, state.Arguments(group.headquarters, {actor}));
            CheckPlan(state, group.headquarters, active);
            Require(!Plan(state, group.headquarters).count("delegated_since"), "stale adoption after toggle");
        };

        stage = "non-player and unassigned";
        cases.At(due);
        cases.CheckAccess(other);
        cases.Reject(Hour, hour);
        cases.ProbeInactive(before, berlin.headquarters);
        stage = "pending and same-hour adoption";
        toggle(berlin, true);
        cases.ProbeInactive(before, berlin.headquarters);
        cases.Dispatch();
        CheckAdopted(state, berlin.headquarters, due);
        cases.Unchanged(before);
        cases.ProbeInactive(before, berlin.headquarters);
        cases.Reject(Hour, hour);

        stage = "entrusted versus manual";
        reload();
        toggle(berlin, true);
        cases.Dispatch();
        CheckAdopted(state, berlin.headquarters, due - 1);
        cases.CheckAccess(other);
        cases.Unchanged(before);
        cases.Act(berlin, breslau, before, due);

        stage = "released versus still entrusted";
        reload();
        toggle(berlin, true);
        toggle(breslau, true);
        cases.Dispatch();
        CheckAdopted(state, berlin.headquarters, due - 1);
        CheckAdopted(state, breslau.headquarters, due - 1);
        toggle(berlin, false);
        cases.Unchanged(before);
        cases.Act(breslau, berlin, before, due);
        Require(Plan(state, berlin.headquarters).at("active") == Value(false)
            && !Plan(state, berlin.headquarters).count("delegated_since"), "released corps was readopted");
        passed = true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_DELEGATED_SERVICES_FAILED " << stage << ": " << error.what() << std::endl;
    }
    catch (...)
    {
        std::cerr << "ASSEMBLY_DELEGATED_SERVICES_FAILED " << stage << ": unexpected exception" << std::endl;
    }
    Save restored;
    if (!storage.Load(engine, opening) || !storage.Save(engine, restored) || restored != opening)
    {
        std::cerr << "ASSEMBLY_DELEGATED_SERVICES_RESTORE_FAILED" << std::endl;
        return false;
    }
    if (passed)
        std::cout << "ASSEMBLY_DELEGATED_SERVICES gates=ok adoption=ok isolation=ok release=ok air_rebase=ok fleet_return=ok" << std::endl;
    return passed;
}

}
