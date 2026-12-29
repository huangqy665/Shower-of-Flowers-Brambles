#pragma once

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <map>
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

namespace dillen::tests::assembly_ai_sealift_gather {

using assembly_service::Entity;
using assembly_service::Integer;
using assembly_service::Require;
using assembly_service::Scenario;
using assembly_service::Value;
using assembly_theatre_rebuild::Member;
using assembly_theatre_rebuild::Probe;
using Object = Value::Object;
using List = Value::List;
using Countries = std::map<std::string, Entity>;

inline void Policy(const kernel::FrozenRuntimeCatalog& catalog)
{
    const auto* definition = catalog.FindDefinition(kernel::StableMechanismDefinitionId(
        kernel::StableMechanismTypeId("dillen.ai.scheduler"), "dillen.ai.default"));
    Require(definition != nullptr, "missing AI definition");
    const auto* algorithm = catalog.FindAlgorithm(definition->algorithm, definition->algorithmVersion);
    const auto* scripts = catalog.Scripts();
    Require(algorithm && scripts, "missing prepared sealift policy");
    const auto invoke = [&](const char* entry, Object frame, kernel::MechanismValueKind kind) {
        runtime::AlgorithmExecutionBudget budget(algorithm->executionPolicy);
        const auto charge = [&](std::size_t work) {
            return work <= UINT32_MAX && budget.Consume(static_cast<std::uint32_t>(work));
        };
        Value result;
        std::string message;
        const auto ok = scripts->Invoke(entry, Value(std::move(frame)), kind, charge, result, message);
        Require(ok, std::string(entry) + ": " + message);
        return result;
    };
    const auto run = [&](const List& heads, const List& units) {
        List projected;
        for (const auto& request : heads)
        {
            auto frame = std::get<Object>(request.data);
            frame["units"] = Value(units);
            projected.push_back(invoke("ai_sealift_gather_head", std::move(frame), kernel::MechanismValueKind::Object));
        }
        return std::get<List>(invoke("ai_sealift_gather", {{"heads", Value(std::move(projected))}},
            kernel::MechanismValueKind::List).data);
    };
    const auto number = [](Integer value) { return Value(value); };
    const auto ship = [](bool transport, double strength) {
        return Value(Object{{"transport", Value(transport)}, {"capital", Value(false)}, {"strength", Value(strength)},
            {"full", Value(100.0)}, {"organisation", Value(20.0)}, {"most", Value(20.0)}});
    };
    const auto fleet = [&](const char* id, Integer location, double capacity) {
        return Object{{"id", Value(id)}, {"key", Value(id)}, {"location", number(location)}, {"outlet", number(0)},
            {"capacity", Value(capacity)}, {"ledger", Value(false)}, {"used", number(0)}, {"cargo", number(0)},
            {"weights", Value(List{})}, {"count", number(1)}, {"ships", Value(List{ship(true, 100.0)})},
            {"status", Value("idle")}, {"route", number(0)}, {"withdrawing", Value(false)}, {"arriving", Value(false)},
            {"mission", Value("none")}, {"order", Value("none")}, {"destination", Value(List{})},
            {"enabled", Value(false)}, {"mode", Value("none")}, {"lineage", Value(List{})}};
    };
    const auto superior = [&](const char* id, Integer weight) {
        return Value(Object{{"id", Value(id)}, {"active", Value(true)}, {"weight", number(weight)}});
    };
    const auto head = [&](const char* id, Integer priority, Integer port, Integer weight, List legal) {
        return Value(Object{{"id", Value(id)}, {"order", number(priority)}, {"port", number(port)},
            {"weight", number(weight)}, {"legal", Value(std::move(legal))}});
    };
    const auto gather = [&](Integer weight, const List& units) {
        List legal;
        for (const auto& unit : units) legal.emplace_back(Member<std::string>(std::get<Object>(unit.data), "id"));
        return run({head("target", 1, 5020, weight, std::move(legal))}, units);
    };
    const auto attach = [](const char* id, const char* destination = "target") {
        return Value(Object{{"unit", Value(id)}, {"head", Value(destination)}});
    };

    const auto local = Value(fleet("local", 5020, 5.99));
    const auto nearSea = Value(fleet("sea", 11226, 5.0));
    const auto distant = Value(fleet("distant", 5315, 8.0));
    Require(gather(5, {distant, nearSea, local}) == List{attach("local")}, "wrong same-port or distance score");
    Require(gather(6, {distant, nearSea, local}) == List{attach("local"), attach("sea")},
        "capacity must truncate per fleet; 98 sea distance beats three more slots at 1365");
    Require(gather(1, {local, Value(fleet("larger", 5315, 9.0))}) == List{attach("larger")},
        "four extra slots must outweigh a distance of 1365");
    Require(gather(1, {local, Value(fleet("remote", 1, 16.0)), Value(fleet("isolated", 14130, 200.0))})
        == List{attach("remote")}, "4000 is a score cap, not a range; unreachable water must be excluded");
    auto later = fleet("later", 5020, 5.0), earlier = fleet("earlier", 5020, 5.0);
    later["key"] = Value("dillen.force.a.b.0.10");
    earlier["key"] = Value("dillen.force.a.b.0.2");
    Require(gather(5, {Value(later), Value(earlier)}) == List{attach("earlier")}, "numeric formation order tie");

    auto loaded = fleet("loaded", 11226, 8.9);
    loaded["cargo"] = number(2);
    loaded["weights"] = Value(List{Value(1.9), Value(1.9)});
    Require(gather(8, {local, Value(loaded)}) == List{attach("loaded")},
        "floor each passenger separately, rank on free room and credit full capacity");
    loaded["weights"] = Value(List{Value(2.0), Value(1.9)});
    Require(gather(5, {Value(loaded), local}) == List{attach("local")}, "failed to deduct cargo before scoring");
    loaded["weights"] = Value(List{Value(4.0), Value(4.0)});
    Require(gather(1, {Value(loaded)}).empty(), "full ship");
    loaded["weights"] = Value(List{Value(5.0), Value(4.0)});
    Require(gather(1, {Value(loaded)}).empty(), "overloaded ship");

    auto held = fleet("held", 5020, 5.9);
    held["lineage"] = Value(List{superior("target", 5)});
    Require(gather(5, {Value(held), local}).empty(), "ignored existing lift");
    Require(gather(6, {Value(held), local}) == List{attach("local")}, "took a fleet from the requesting agent");
    held["ships"] = Value(List{ship(true, 49.999)});
    Require(gather(5, {Value(held), local}) == List{attach("local")}, "empty transport needing port counted as ready");
    held["cargo"] = number(1);
    held["weights"] = Value(List{Value(1.0)});
    Require(gather(5, {Value(held), local}).empty(), "worn transport already carrying passengers was omitted");

    auto reserved = fleet("reserved", 5020, 100.0);
    reserved["lineage"] = Value(List{superior("intermediate", 0), superior("other", 1)});
    auto screen = fleet("screen", 5020, 100.0);
    screen["ships"] = Value(List{ship(false, 100.0)});
    auto busy = fleet("busy", 5020, 100.0), moving = fleet("moving", 5020, 100.0);
    busy["mode"] = Value("invasion");
    moving["route"] = number(1);
    auto ordered = fleet("ordered", 5020, 100.0);
    ordered["mission"] = Value("support_attack");
    ordered["destination"] = Value(List{number(5315)});
    Require(gather(100, {Value(reserved), Value(screen), Value(busy), Value(moving), Value(ordered), local})
        == List{attach("local")}, "violated superior demand, type or blocking order");
    Require(run({head("target", 1, 5020, 1, {Value("sea")})}, {local, nearSea}) == List{attach("sea")},
        "illegal reparent chosen");
    Require(run({}, {local}).empty() && run({head("target", 1, 0, 1, {Value("local")}),
        head("other", 2, 5020, 0, {Value("local")})}, {local}).empty(), "gathered without a port or demand");
    Require(run({head("second", 2, 5020, 9, {Value("local")}), head("first", 1, 5020, 9, {Value("local")})}, {local})
        == List{attach("local", "first"), attach("local", "second")}, "per-agent selection must use the same snapshot");
    const List both{Value("local"), Value("sea")};
    Require(run({head("second", 2, 5315, 1, both), head("first", 1, 5020, 1, both)},
        {local, Value(fleet("sea", 5315, 5.0))}) == List{attach("local", "first"), attach("sea", "second")},
        "each theatre must rank against its own sea chart in a separate invocation");
}

inline bool Check(host::StandaloneSession& session, const Countries& countries, std::uint64_t worldId,
    const kernel::AlgorithmExecutionPolicy& policy, const kernel::AlgorithmExecutionPolicy& commandPolicy,
    const std::vector<std::uint8_t>& opening)
{
    std::string stage = "frozen policy";
    try
    {
        Policy(session.Runtime().Catalog());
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

        Entity actor{}, player{};
        for (const auto& entry : countries)
        {
            const auto country = entry.second;
            if (!state.Field<bool>(country, "dillen.country.lifecycle", "active")) continue;
            for (const auto site : state.Related(country, Scenario::control))
            {
                if (probe.Source(site) == 5020) actor = country;
                if (probe.Source(site) == 1861) player = country;
            }
            if (actor.value && player.value) break;
        }
        Require(actor.value && player.value && actor != player, "missing historical coastal and player countries");
        const auto districts = probe.Read(actor);
        const auto target = districts.headquarters.at(5020), donor = districts.headquarters.at(5315);
        probe.Apply("dillen.ai.session::initialize", world, {player});
        probe.Apply("dillen.ai.lua.agents::bind", actor, {world});
        constexpr auto node = "dillen.force.node";
        constexpr auto parent = "dillen.force.parent";
        constexpr auto reparent = "dillen.force.commands::reparent";
        const auto put = [&](Entity entity, const char* type, const char* field, Value value) {
            const auto component = kernel::StableComponentTypeId(type);
            const auto slot = sandbox.Catalog().ResolveComponentFieldSlot(component, 1, field);
            Require(slot.has_value(), std::string(type) + "." + field);
            kernel::WorldTransaction setup;
            setup.commands.push_back(kernel::WorldCommand::SetComponentField(entity, component, *slot, std::move(value)));
            Require(static_cast<bool>(sandbox.ApplyImmediate(setup, sandbox.Query().Tick())), "isolated fixture field");
        };
        const auto post = [&](Entity head, Integer port, Integer weight) {
            auto values = probe.Values(head);
            values["sealift_plan"] = Value(Object{{"port", Value(port)}, {"weight", Value(weight)},
                {"embark", Value(Integer{0})}, {"debark", Value(Integer{0})}, {"targets", Value(Object{})}});
            put(head, node, "values", Value(std::move(values)));
        };
        const auto gather = [&] { return probe.Apply("dillen.ai.sealift::gather", actor, {world}); };
        stage = "historical transport roster";
        Entity carrier{};
        std::map<Entity, std::vector<Entity>> protectedParents;
        for (const auto unit : state.Related(actor, "dillen.country.force_node"))
        {
            if (state.Field<std::string>(unit, node, "kind") != "navy") continue;
            const auto parents = state.Related(unit, parent);
            if (state.Field<bool>(unit, Scenario::transport, "capacity_ready")
                && state.Field<double>(unit, Scenario::transport, "effective_capacity") >= 1.0)
            {
                bool transports = false;
                for (const auto part : state.Related(unit, parent, true))
                {
                    if (state.Field<std::string>(part, node, "kind") != "ship") continue;
                    const auto* type = session.StaticDefinitions().Resolve(
                        Member<kernel::MechanismReference>(probe.Values(part), "type"));
                    Require(type != nullptr, "missing historical ship type");
                    if (type->fields.count("transport") && type->fields.at("transport") == Value(true)) transports = true;
                }
                if (!carrier.value && transports && state.Predicate(reparent, state.Arguments(unit, {actor, target}))
                    && (parents == std::vector<Entity>{donor} || state.Predicate(reparent, state.Arguments(unit, {actor, donor}))))
                {
                    carrier = unit;
                    if (parents != std::vector<Entity>{donor}) state.Apply(reparent, state.Arguments(unit, {actor, donor}));
                    continue;
                }
                put(unit, Scenario::transport, "capacity_ready", Value(false));
            }
            protectedParents.emplace(unit, parents);
        }
        Require(carrier.value != 0, "no legal historical naval transport with an authoritative capacity");
        const auto places = state.Related(carrier, Scenario::location), bases = state.Related(carrier, Scenario::base);
        const auto route = probe.Field(carrier, Scenario::movement, "route");
        const auto idle = [&](const char* reason) {
            Require(gather().effects.commands.empty() && state.Related(carrier, parent) == std::vector<Entity>{donor}, reason);
        };
        stage = "plan and authority guards";
        idle("absent request");
        post(target, 5020, 1);
        post(donor, 0, 1);
        idle("pulled from a theatre with sea demand but no usable port");
        post(donor, 0, 0);
        put(actor, "dillen.country.control", "ai", Value(false));
        idle("human control");
        put(actor, "dillen.country.control", "ai", Value(true));
        put(world, "dillen.ai.session", "player", Value(probe.Ref(actor)));
        idle("player with AI flag");
        put(world, "dillen.ai.session", "player", Value(probe.Ref(player)));
        put(carrier, "dillen.force.sea_air_mission", "enabled", Value(true));
        idle("fleet with a mission");
        put(carrier, "dillen.force.sea_air_mission", "enabled", Value(false));
        put(carrier, Scenario::transport, "capacity_ready", Value(false));
        idle("unresolved carrying profile");
        put(carrier, Scenario::transport, "capacity_ready", Value(true));

        stage = "legal attach and replay";
        const auto plan = probe.Values(target);
        Require(!gather().effects.commands.empty() && state.Related(carrier, parent) == std::vector<Entity>{target},
            "transport not attached");
        Require(gather().effects.commands.empty() && probe.Values(target) == plan, "changed request or issued duplicate attach");
        Require(state.Related(carrier, Scenario::location) == places && state.Related(carrier, Scenario::base) == bases
            && probe.Field(carrier, Scenario::movement, "route") == route, "gather sailed or rebased a fleet");
        for (const auto& entry : protectedParents)
            Require(state.Related(entry.first, parent) == entry.second, "reparented an unrelated fleet");
        Require(session.Runtime().Query().Revision() == revision, "changed original world");
        std::cout << "ASSEMBLY_AI_SEALIFT_GATHER carrier=" << carrier.value << std::endl;
        return true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_AI_SEALIFT_GATHER_FAILED " << stage << " " << error.what() << std::endl;
        return false;
    }
}

}
