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

namespace dillen::tests::assembly_ai_theatre_balance {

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
    Require(algorithm && scripts, "missing frozen theatre balance policy");
    const auto number = [](Integer value) { return Value(value); };
    const auto run = [&](List heads, List units, List preparations = {}) {
        runtime::AlgorithmExecutionBudget budget(algorithm->executionPolicy);
        const auto charge = [&](std::size_t work) {
            return work <= UINT32_MAX && budget.Consume(static_cast<std::uint32_t>(work));
        };
        Value result;
        std::string message;
        const auto ok = scripts->Invoke("ai_theatre_balance", Value(Object{
            {"heads", Value(std::move(heads))}, {"units", Value(std::move(units))},
            {"territory", Value(Object{})}, {"preparing", Value(std::move(preparations))},
            {"attackers", Value(List{})}, {"defenders", Value(List{})}, {"allies", Value(List{})}}),
            kernel::MechanismValueKind::List, charge, result, message);
        Require(ok, "ai_theatre_balance: " + message);
        return std::get<List>(result.data);
    };
    const auto head = [&](const char* id, Integer order, Integer need, Integer count) {
        return Object{{"id", Value(id)}, {"order", number(order)}, {"count", number(count)}, {"need", number(need)},
            {"stance", number(2)}, {"location", number(5020)}, {"hot", Value(false)}, {"line", Value(Object{})},
            {"area", Value(List{number(5020), number(5315)})}, {"objectives", Value(List{})},
            {"service", Value(Object{})}, {"targets", Value(Object{})}, {"regions", Value(List{})},
            {"sectors", Value(List{Value(Object{{"enemy", Value("other")}, {"hot", Value(false)},
                {"provinces", Value(List{Value("5020")})}})})}};
    };
    const auto unit = [&](const char* id, const char* parent, Integer location, const char* type = "infantry_brigade",
                          double speed = 4.0) {
        return Object{{"id", Value(id)}, {"key", Value(id)}, {"parent", Value(parent)}, {"kind", Value("division")},
            {"members", number(1)}, {"place", Value(Object{{"id", number(location)}, {"area", number(5020)},
                {"terrain", Value(List{Value("plains")})}, {"points", Value(10.0)}, {"depot", Value(false)}})},
            {"parts", Value(List{Value(Object{{"type", Value(type)}, {"strength", Value(1.0)},
                {"speed", Value(speed)}, {"softness", Value(1.0)}})})}};
    };
    const auto order = [](const char* id, const char* destination = "target", Integer count = 1) {
        return Value(Object{{"unit", Value(id)}, {"head", Value(destination)}, {"donor", Value("donor")},
            {"divisions", Value(count)}});
    };
    auto target = head("target", 2, 1, 0), donor = head("donor", 1, 0, 2);
    const auto nearUnit = Value(unit("near", "donor", 5020));
    const auto farUnit = Value(unit("far", "donor", 5315));
    const auto give = [&](List units) { return run({Value(donor), Value(target)}, std::move(units)); };
    Require(give({farUnit, nearUnit}) == List{order("near")}, "pick nearest, not first");
    Require(give({farUnit}).empty(), "farthest candidate scored above zero");
    target["sectors"] = Value(List{});
    Require(give({nearUnit, farUnit}).empty(), "frontless normal transfer");
    target = head("target", 2, 10, 6);
    donor = head("donor", 1, 10, 10);
    Require(give({nearUnit, farUnit}).empty(), "strict single precision ratio threshold");
    donor["count"] = number(12);
    Require(give({nearUnit, farUnit}) == List{order("near")}, "ratio surplus");
    donor["hot"] = Value(true);
    Require(give({nearUnit, farUnit}).empty(), "defensive wartime donor");
    donor = head("donor", 1, 0, 3);
    target = head("target", 2, 2, 0);
    const auto command = [&](const char* id, const char* kind, const char* parent, Integer members) {
        auto result = unit(id, parent, 5020);
        result["kind"] = Value(kind);
        result["parts"] = Value(List{});
        result["members"] = number(members);
        return Value(std::move(result));
    };
    const auto army = command("army", "army", "donor", 1);
    const auto first = Value(unit("first", "corps", 5020)), second = Value(unit("second", "corps", 5020));
    Require(give({army, command("corps", "corps", "army", 2), second, first, farUnit})
        == List{order("army", "target", 2)}, "two complete command levels");
    Require(give({army, command("corps", "corps", "army", 3), second, first, farUnit})
        == List{order("first"), order("second")}, "unavailable sibling swept into a transfer");
    donor["targets"] = Value(Object{{"corps", number(5315)}, {"near", number(5315)}});
    Require(give({army, command("corps", "corps", "army", 2), first, second, nearUnit}).empty(),
        "sealift reservations lost on the command chain");
    donor["targets"] = Value(Object{});
    donor["line"] = Value(Object{{"committed", Value(Object{{"near", Value(true)}})}});
    Require(give({nearUnit, Value(unit("air", "donor", 5020, "paratrooper_brigade")),
        Value(unit("guard", "donor", 5020, "garrison_brigade"))}).empty(), "committed, airborne or key garrison");
    donor["line"] = Value(Object{{"hot_area", Value(List{number(5020)})}});
    Require(give({nearUnit, Value(unit("other", "donor", 5020))}) == List{order("near")}, "last border guard");
    donor["line"] = Value(Object{});
    donor["regional_need"] = Value(Object{{"5020", number(1)}});
    Require(give({nearUnit, Value(unit("other", "donor", 5020))}) == List{order("near")}, "area reserve consumed twice");

    donor = head("donor", 1, 0, 2);
    target = head("target", 2, 1, 0);
    target["hot"] = Value(true);
    const auto tank = Value(unit("tank", "donor", 5315, "armor_brigade"));
    const auto slow = Value(unit("slow", "donor", 5020, "infantry_brigade", 1.999));
    Require(give({slow, tank}) == List{order("tank")}, "mobile priority, duplicate selection or slow surplus");
    Require(give({slow, nearUnit}) == List{order("near")}, "fast-only threshold");
    auto peace = head("peace", 3, 10, 0);
    Require(run({Value(peace), Value(donor), Value(target)}, {nearUnit, farUnit}) == List{order("near", "target")},
        "war priority or duplicate daily transfer");
    target["hot"] = Value(false);
    donor["sectors"] = Value(List{});
    Require(run({Value(target), Value(donor)}, {tank}, {Value("other")}) == List{order("tank")},
        "prepared frontier did not take connected mobile forces");
    donor["hot"] = Value(true);
    Require(run({Value(target), Value(donor)}, {tank}, {Value("other")}).empty(), "war candidate gave away armor");
}

inline bool Check(host::StandaloneSession& session, const Countries& countries, std::uint64_t worldId,
    const kernel::AlgorithmExecutionPolicy& policy, const kernel::AlgorithmExecutionPolicy& commandPolicy,
    const std::vector<std::uint8_t>& opening)
{
    std::string stage = "frozen policy";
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
        Entity actor{}, player{};
        for (const auto& entry : countries)
        {
            if (!state.Field<bool>(entry.second, "dillen.country.lifecycle", "active")) continue;
            for (const auto site : state.Related(entry.second, Scenario::control))
            {
                if (probe.Source(site) == 5020) actor = entry.second;
                if (probe.Source(site) == 1861) player = entry.second;
            }
            if (actor.value && player.value) break;
        }
        Require(actor.value && player.value && actor != player, "missing historical countries");
        const auto districts = probe.Read(actor);
        const auto donor = districts.headquarters.at(5315), target = districts.headquarters.at(5020);
        probe.Apply("dillen.ai.session::initialize", world, {player});
        probe.Apply("dillen.ai.lua.agents::bind", actor, {world});
        constexpr auto node = "dillen.force.node";
        constexpr auto parent = "dillen.force.parent";
        constexpr auto reparent = "dillen.force.commands::reparent";
        const auto balance = [&] { return probe.Apply("dillen.ai.planning::balance", actor, {world}); };
        const auto put = [&](Entity entity, const char* component, const char* field, Value value) {
            const auto type = kernel::StableComponentTypeId(component);
            const auto slot = sandbox.Catalog().ResolveComponentFieldSlot(type, 1, field);
            Require(slot.has_value(), std::string(component) + "." + field);
            kernel::WorldTransaction setup;
            setup.commands.push_back(kernel::WorldCommand::SetComponentField(entity, type, *slot, std::move(value)));
            Require(static_cast<bool>(sandbox.ApplyImmediate(setup, sandbox.Query().Tick())), "isolated fixture field");
        };
        const auto key = [&](Entity unit) {
            const auto reference = state.Reference(unit);
            return std::to_string(static_cast<unsigned>(reference.kind)) + ":" + std::to_string(reference.type)
                + ":" + std::to_string(reference.value);
        };
        stage = "historical land formation";
        Entity chosen{};
        Object reserved;
        const auto roster = state.Related(actor, "dillen.country.force_node");
        for (const auto unit : roster)
        {
            if (state.Field<std::string>(unit, node, "kind") != "division") continue;
            const auto places = state.Related(unit, Scenario::location);
            if (!chosen.value && places.size() == 1 && probe.Source(places.front()) > 0
                && state.Field<std::string>(unit, Scenario::movement, "status") == "idle"
                && state.Predicate(reparent, state.Arguments(unit, {actor, target}))
                && state.Predicate(reparent, state.Arguments(unit, {actor, donor})))
            {
                bool infantry = false;
                for (const auto part : state.Related(unit, parent, true))
                {
                    if (state.Field<std::string>(part, node, "kind") != "regiment") continue;
                    const auto* type = session.StaticDefinitions().Resolve(
                        Member<kernel::MechanismReference>(probe.Values(part), "type"));
                    Require(type != nullptr, "missing historical regiment type");
                    if (type->fields.at("source_key") == Value("infantry_brigade")) infantry = true;
                }
                if (infantry)
                {
                    chosen = unit;
                    continue;
                }
            }
            reserved[key(unit)] = Value(Integer{5315});
        }
        Require(chosen.value != 0, "no legal infantry division");
        if (state.Related(chosen, parent) != std::vector<Entity>{donor})
            probe.Apply(reparent, chosen, {actor, donor});
        const auto places = state.Related(chosen, Scenario::location);
        const auto route = probe.Field(chosen, Scenario::movement, "route");
        const auto original = probe.Values(chosen);
        std::map<Entity, std::vector<Entity>> parents;
        for (const auto unit : roster)
            if (unit != chosen) parents.emplace(unit, state.Related(unit, parent));

        probe.Apply("dillen.ai.armies::measure", actor, {world});
        const auto land = probe.Field(actor, "dillen.country.ai", "plan_land");
        const auto transfer = Member<Integer>(Member<Object>(std::get<Object>(land.data), "by_unit"), key(chosen));
        Require(transfer > 0, "missing measured division power");
        const auto prepare = [&](Entity head, bool request) {
            auto values = probe.Values(head);
            auto district = Member<Object>(values, "theatre_partition");
            auto plan = Member<Object>(values, "plan");
            Require(Member<bool>(plan, "active"), "unbound theatre");
            plan["objectives"] = Value(List{});
            district["hot"] = Value(false);
            district["sectors"] = Value(List{Value(Object{{"hot", Value(false)}, {"enemy", Value("")},
                {"provinces", Value(List{Value(std::to_string(probe.Source(places.front())))})}})});
            values["theatre_partition"] = Value(std::move(district));
            values["plan"] = Value(std::move(plan));
            values["agent_commitment"] = Value(Object{});
            values["plan_assessment"] = Value(Object{{"our_power", Value(request ? Integer{0} : transfer)},
                {"division_count", Value(Integer{request ? 0 : 1})},
                {"division_need", Value(Integer{request ? 1 : 0})}});
            values["sealift_plan"] = Value(Object{{"targets", Value(reserved)}});
            return values;
        };
        const auto receiving = prepare(target, true), giving = prepare(donor, false);
        put(target, node, "values", Value(receiving));
        put(donor, node, "values", Value(giving));
        const auto idle = [&](const char* reason) {
            Require(balance().effects.commands.empty() && state.Related(chosen, parent) == std::vector<Entity>{donor}, reason);
        };
        stage = "authority and mission guards";
        put(actor, "dillen.country.control", "ai", Value(false));
        idle("manual control");
        put(actor, "dillen.country.control", "ai", Value(true));
        put(world, "dillen.ai.session", "player", Value(probe.Ref(actor)));
        idle("session player");
        put(world, "dillen.ai.session", "player", Value(probe.Ref(player)));
        auto absent = giving;
        absent["plan_assessment"] = Value(Object{});
        put(donor, node, "values", Value(std::move(absent)));
        idle("missing assessment");
        auto delegated = giving;
        auto plan = Member<Object>(giving, "plan");
        plan["delegated_since"] = Value(Integer{0});
        delegated["plan"] = Value(std::move(plan));
        put(donor, node, "values", Value(std::move(delegated)));
        idle("delegated theatre");
        auto embarking = giving;
        reserved[key(chosen)] = Value(Integer{5315});
        embarking["sealift_plan"] = Value(Object{{"targets", Value(reserved)}});
        put(donor, node, "values", Value(std::move(embarking)));
        idle("reserved passenger");
        put(donor, node, "values", Value(giving));
        auto loan = original;
        loan["expeditionary_owner"] = Value(probe.Ref(player));
        put(chosen, node, "values", Value(std::move(loan)));
        idle("expeditionary formation");
        put(chosen, node, "values", Value(original));
        const auto mission = probe.Field(chosen, Scenario::transport, "mission");
        put(chosen, Scenario::transport, "mission", Value("invasion"));
        idle("transport mission");
        put(chosen, Scenario::transport, "mission", mission);
        put(chosen, Scenario::movement, "withdrawing", Value(true));
        idle("retreating division");
        put(chosen, Scenario::movement, "withdrawing", Value(false));
        auto assigned = original;
        assigned["land_order"] = Value(Object{{"kind", Value("paradrop")}});
        put(chosen, node, "values", Value(std::move(assigned)));
        idle("assigned airborne mission");
        put(chosen, node, "values", Value(original));
        stage = "native reparent";
        Require(state.Predicate(reparent, state.Arguments(chosen, {actor, target})), "native eligibility changed");
        Require(!balance().effects.commands.empty() && state.Related(chosen, parent) == std::vector<Entity>{target},
            "eligible division not reparented");
        Require(balance().effects.commands.empty(), "duplicate transfer");
        auto afterReceiving = receiving, afterGiving = giving;
        const auto update = [](Object& values, Integer count, Integer power) {
            auto& assessment = std::get<Object>(values.at("plan_assessment").data);
            assessment["our_power"] = Value(power);
            assessment["division_count"] = Value(count);
        };
        update(afterReceiving, 1, transfer);
        update(afterGiving, 0, 0);
        Require(probe.Values(target) == afterReceiving && probe.Values(donor) == afterGiving, "incorrect power transfer");
        Require(state.Related(chosen, Scenario::location) == places && probe.Field(chosen, Scenario::movement, "route") == route,
            "balance moved a division");
        for (const auto& entry : parents)
            Require(state.Related(entry.first, parent) == entry.second, "unrelated command changed");
        Require(session.Runtime().Query().Revision() == revision, "changed original world");
        std::cout << "ASSEMBLY_AI_THEATRE_BALANCE division=" << chosen.value << std::endl;
        return true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_AI_THEATRE_BALANCE_FAILED " << stage << " " << error.what() << std::endl;
        return false;
    }
}

}
