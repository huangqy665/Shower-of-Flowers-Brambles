#pragma once

#include <cstdint>
#include <iostream>
#include <map>
#include <string>
#include <utility>
#include <vector>
#include "algorithm_execution_budget.hpp"
#include "assembly_service_movement_acceptance.hpp"
#include "assembly_theatre_rebuild_cases.hpp"
#include "authoritative_world.hpp"
#include "frozen_runtime_catalog.hpp"
#include "mechanism_ids.hpp"
#include "runtime_persistence.hpp"

namespace dillen::tests::assembly_ai_commander_pass {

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

inline void Policy(const kernel::FrozenRuntimeCatalog& catalog)
{
    const auto* definition = catalog.FindDefinition(kernel::StableMechanismDefinitionId(
        kernel::StableMechanismTypeId("dillen.ai.scheduler"), "dillen.ai.default"));
    Require(definition && definition->algorithm == kernel::StableAlgorithmId("dillen.ai.tick"), "missing AI tick");
    const auto* algorithm = catalog.FindAlgorithm(definition->algorithm, definition->algorithmVersion);
    const auto* scripts = catalog.Scripts();
    Require(algorithm && scripts, "unprepared commander policy");
    const auto post = [](const char* branch, Integer rank, Integer minimum = 0) {
        return Value(Object{{"branch", Value(branch)}, {"rank", Value(rank)}, {"minimum_subunits", Value(minimum)}});
    };
    const Object posts{{"division", post("land", 1, 2)}, {"corps", post("land", 2)}, {"army", post("land", 3)},
        {"armygroup", post("land", 4)}, {"theatre", post("land", 4)}, {"navy", post("sea", 0)}, {"air", post("air", 0)}};
    const auto officer = [](const char* id, Integer line, Integer rank, Integer maximum, List traits = {}, const char* branch = "land") {
        return Value(Object{{"id", Value(id)}, {"rank", Value(rank)}, {"max_skill", Value(maximum)}, {"branch", Value(branch)},
            {"path", Value("leaders/AAA.txt")}, {"line", Value(line)}, {"column", Value(Integer{1})}, {"traits", Value(std::move(traits))}});
    };
    const auto unit = [](const char* id, const char* kind, List parts = {}, double received = 1.0, List weather = {}) {
        return Value(Object{{"id", Value(id)}, {"key", Value(std::string("dillen.force.aa.bb.0.") + id)}, {"kind", Value(kind)},
            {"count", Value(static_cast<Integer>(parts.size()))}, {"parts", Value(std::move(parts))},
            {"received", Value(received)}, {"weather", Value(std::move(weather))}});
    };
    const auto part = [](const char* key, double supplies, double fuel) {
        return Value(Object{{"key", Value(key)}, {"supplies", Value(supplies)}, {"fuel", Value(fuel)}, {"softness", Value(1.0)}});
    };
    const auto order = [](const char* unitId, const char* officerId, Integer rank = 0) {
        Object result{{"unit", Value(unitId)}, {"officer", Value(officerId)}};
        if (rank) result["rank"] = Value(rank);
        return Value(std::move(result));
    };
    const List traits{Value(Object{{"source_key", Value("attack")}, {"offence_modifier", Value(0.1)}}),
        Value(Object{{"source_key", Value("cold")}, {"winter_attrition", Value(-0.5)}}),
        Value(Object{{"source_key", Value("supply")}, {"supply_consumption", Value(-0.25)}}),
        Value(Object{{"source_key", Value("cut")}, {"out_of_supply_modifier", Value(-0.2)}})};
    const auto verify = [&](const char* action, List units, List officers, List expected, const char* reason) {
        runtime::AlgorithmExecutionBudget budget(algorithm->executionPolicy);
        const auto charge = [&](std::size_t work) {
            return work <= UINT32_MAX && budget.Consume(static_cast<std::uint32_t>(work));
        };
        Value result;
        std::string message;
        const Value frame(Object{{"action", Value(action)}, {"posts", Value(posts)}, {"traits", Value(traits)},
            {"units", Value(std::move(units))}, {"officers", Value(std::move(officers))}});
        const bool ok = scripts->Invoke("ai_commander_pass", frame, kernel::MechanismValueKind::List, charge, result, message);
        Require(ok && result == Value(expected), std::string(reason) + " " + message);
    };
    const auto foot = part("infantry_brigade", 1.0, 0.0);
    const List division{foot, foot};
    const auto first = officer("first", 1, 1, 4);
    verify("assign", {unit("10", "division", division), unit("1", "division", {foot}), unit("2", "division", division)},
        {officer("late", 3, 1, 6), officer("quarter", 2, 1, 5), first, officer("inactive", 4, 0, 9)},
        {order("2", "quarter"), order("10", "late")}, "OOB/service order, exact 125 percent, one-brigade exclusion");
    verify("assign", {unit("1", "division", division), unit("2", "division", division), unit("3", "division", division)},
        {officer("last", 3, 1, 4), officer("middle", 2, 1, 4, {Value("attack")}), first},
        {order("1", "first"), order("2", "middle"), order("3", "last")}, "20 percent must not replace; queue order");
    verify("assign", {unit("1", "navy"), unit("2", "air")}, {first, officer("sea", 2, 3, 4, {}, "sea"),
        officer("air", 3, 2, 4, {}, "air")}, {order("1", "sea"), order("2", "air")}, "unrestricted naval and air ranks");
    verify("assign", {unit("1", "division", {foot, part("armor_brigade", 1.0, 3.0)})},
        {first, officer("fuel", 2, 1, 4, {Value("supply")})}, {order("1", "fuel")}, "supply plus fuel per brigade");
    const auto police = part("police_brigade", 0.03, 0.0);
    verify("assign", {unit("1", "division", {police, police})}, {officer("tiny", 1, 1, 1, {Value("supply")})},
        {}, "garrison half fit below absolute threshold");
    verify("assign", {unit("1", "division", division, 0.5)}, {first, officer("cut", 2, 1, 4, {Value("cut")})},
        {order("1", "cut")}, "formation supply receipt");
    const auto winter = [](Integer picture) {
        return Value(Object{{"province", Value(Integer{2})}, {"cell", Value(Object{{"source_id", Value(Integer{2})},
            {"picture", Value(picture)}, {"temperature", Value(Integer{-5001})}})}});
    };
    for (const Integer picture : {0, 6})
        verify("assign", {unit("1", "division", division, 1.0, {winter(picture)})},
            {first, officer("winter", 2, 1, 4, {Value("cold")})}, {order("1", picture ? "winter" : "first")}, "weather picture");
    verify("promote", {unit("1", "theatre"), unit("2", "army"), unit("3", "corps"), unit("4", "corps"),
        unit("5", "armygroup"), unit("6", "navy"), unit("7", "air"), unit("8", "division", division)},
        {officer("sea", 1, 1, 9, {}, "sea"), officer("second", 3, 1, 2), officer("third", 4, 1, 3),
            officer("senior", 2, 2, 1), officer("fourth", 5, 1, 9)},
        {order("2", "senior", 3), order("5", "second", 4), order("1", "third", 4)}, "first officer blocks corps, then advances");
    verify("promote", {unit("1", "corps"), unit("2", "corps"), unit("3", "theatre")},
        {first, officer("next", 2, 1, 8)}, {order("2", "first", 2), order("3", "next", 4)}, "one promotion per level");
}

inline bool Check(host::StandaloneSession& session, const Countries& countries, std::uint64_t worldId,
    const kernel::AlgorithmExecutionPolicy& policy, const kernel::AlgorithmExecutionPolicy& commandPolicy,
    const std::vector<std::uint8_t>& opening)
{
    std::string stage = "policy";
    try
    {
        Policy(session.Runtime().Catalog());
        stage = "1936 CGX";
        const auto revision = session.Runtime().Query().Revision();
        world::AuthoritativeWorld branch;
        runtime::KernelRuntime sandbox(branch, session.Runtime().Catalog(), runtime::WorldEventRetention::DispatchOnly);
        const Scenario state{sandbox, policy, commandPolicy};
        const Entity world{worldId};
        const Probe probe{session, sandbox, world, policy, commandPolicy};
        const persistence::RuntimePersistenceService storage;
        const auto loaded = storage.Load(sandbox, opening);
        Require(static_cast<bool>(loaded), "load " + loaded.message);
        const auto country = countries.at("CGX"), player = countries.at("GER");
        constexpr auto command = "dillen.force.commander";
        constexpr auto military = "dillen.force.military";
        const auto kind = [&](Entity node) { return state.Field<std::string>(node, "dillen.force.node", "kind"); };
        const auto rank = [&](Entity person) {
            return Member<Integer>(state.Field<Object>(person, "dillen.commander.state", "values"), "rank");
        };
        const auto set = [&](Entity entity, const char* component, const char* field, Value value) {
            const auto type = kernel::StableComponentTypeId(component);
            const auto slot = sandbox.Catalog().ResolveComponentFieldSlot(type, 1, field);
            Require(slot.has_value(), std::string(component) + "." + field);
            kernel::WorldTransaction setup;
            setup.commands.push_back(kernel::WorldCommand::SetComponentField(entity, type, *slot, std::move(value)));
            Require(static_cast<bool>(sandbox.ApplyImmediate(setup, sandbox.Query().Tick())), "fixture field");
        };
        std::map<Integer, Entity> leaders;
        for (const auto person : state.Related(country, "dillen.commander.country", true))
            leaders.emplace(state.Field<Integer>(person, "dillen.commander.identity", "source_id"), person);
        std::map<std::string, std::vector<Entity>> formations;
        for (const auto node : state.Related(country, "dillen.country.force_node")) formations[kind(node)].push_back(node);
        Require(formations["theatre"].size() == 1 && formations["army"].size() == 1 && formations["corps"].size() == 2,
            "CGX historical posts");
        const auto head = formations.at("theatre").front(), army = formations.at("army").front();
        const auto senior = leaders.at(50142), chief = leaders.at(50186);
        Require(rank(senior) == 2 && rank(chief) == 4 && state.Related(head, command).empty(), "CGX historical officers");
        const auto assign = [&] { return probe.Apply("dillen.ai.commanders::assign", country, {}); };
        const auto promote = [&] { return probe.Apply("dillen.ai.commanders::promote", country, {}); };
        probe.Apply("dillen.ai.session::initialize", world, {player});
        assign();
        Require(state.Related(head, command) == std::vector<Entity>{chief}
            && state.Related(army, command) == std::vector<Entity>{leaders.at(50000)}, "CGX high command");
        const auto held = state.Related(senior, command, true);
        Require(held.size() == 1 && kind(held.front()) == "corps", "CGX corps officer");
        stage = "single-step promotion";
        probe.Apply("dillen.commander.dismissal::dismiss", held.front(), {country});
        probe.Apply("dillen.commander.rank::demote", senior, {country});
        promote();
        Require(rank(senior) == 2 && state.Related(held.front(), command).empty()
            && state.Related(head, command) == std::vector<Entity>{chief}, "overshot corps rank or replaced incumbent");
        stage = "protected posts and three-step promotion";
        probe.Apply("dillen.commander.dismissal::dismiss", head, {country});
        probe.Apply("dillen.commander.rank::demote", senior, {country});
        probe.Apply("dillen.commander.rank::demote", chief, {country});
        auto protectedPost = probe.Values(held.front());
        protectedPost["expeditionary_owner"] = Value("GER");
        set(held.front(), "dillen.force.node", "values", Value(std::move(protectedPost)));
        set(world, "dillen.ai.session", "player", Value(state.Reference(country)));
        Require(promote().effects.commands.empty() && assign().effects.commands.empty() && rank(senior) == 1, "player override");
        set(world, "dillen.ai.session", "player", Value(state.Reference(player)));
        promote();
        Require(rank(senior) == 4 && rank(chief) == 3 && state.Related(head, command).empty()
            && state.Related(senior, command, true).empty(), "promotion must not assign or use expeditionary corps");
        const auto children = state.Related(head, "dillen.force.parent", true);
        Entity regiment{};
        for (const auto child : children) if (kind(child) == "regiment") regiment = child;
        Require(regiment.value != 0, "missing CGX headquarters brigade");
        set(regiment, military, "organisation", Value(20.0));
        assign();
        Require(state.Related(head, command) == std::vector<Entity>{senior} && state.Related(held.front(), command).empty()
            && state.Field<double>(regiment, military, "organisation") == 10.0, "assignment bypassed retention or protection");
        assign();
        Require(state.Related(head, command) == std::vector<Entity>{senior}
            && state.Field<double>(regiment, military, "organisation") == 10.0, "incumbent replaced or charged twice");
        stage = "1936 JAP";
        const auto japan = countries.at("JAP");
        const auto result = probe.Apply("dillen.ai.commanders::assign", japan, {});
        Require(!result.effects.commands.empty(), "no historical Japanese assignments");
        for (const auto person : state.Related(japan, "dillen.commander.country", true))
            Require(state.Related(person, command, true).size() <= 1, "duplicate command");
        Require(session.Runtime().Query().Revision() == revision, "modified original world");
        std::cout << "ASSEMBLY_AI_COMMANDER_PASS CGX=ok JAP=ok" << std::endl;
        return true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_AI_COMMANDER_PASS_FAILED " << stage << " " << error.what() << std::endl;
        return false;
    }
}

}
