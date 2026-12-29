#pragma once

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include "algorithm_execution_budget.hpp"
#include "frozen_runtime_catalog.hpp"
#include "mechanism_ids.hpp"
#include "mechanism_value.hpp"

namespace dillen::tests::assembly_plan_frontier {

using Value = kernel::MechanismValue;
using Object = Value::Object;
using List = Value::List;
using Integer = std::int64_t;

inline Value Number(Integer amount) { return Value(amount); }

inline Object& Row(Object& frame, const char* field, std::size_t index)
{
    return std::get<Object>(std::get<List>(frame.at(field).data).at(index).data);
}

inline Value Peer(const char* tag, Integer owns, List factions = {})
{
    return Value(Object{{"tag", Value(tag)}, {"owns", Number(owns)}, {"exile", Value(false)},
        {"factions", Value(std::move(factions))}, {"masters", Value(List{})}, {"attackers", Value(List{})},
        {"defenders", Value(List{})}, {"fellows", Value(List{})}, {"partners", Value(List{})},
        {"alignment", Value(Object{{"x", Value(0.0)}, {"y", Value(0.0)}})}, {"threats", Value(Object{})}});
}

inline Value Site(const char* owner, Integer area, Integer naval = 0, Integer infra = 1000)
{
    return Value(Object{{"owner", Value(owner)}, {"area", Number(area)}, {"infra", Number(infra)},
        {"fort", Number(0)}, {"coastal", Number(0)}, {"air", Number(0)}, {"air_raw", Number(0)},
        {"naval", Number(naval)}, {"naval_raw", Number(1000 * naval)}, {"port", Value(naval > 0)},
        {"ic", Number(0)}, {"strategic", Value(false)}, {"vp", Value(0.0)}});
}

inline Value Neighbor(const char* tag, Integer capital, bool leader, Integer naval = 0)
{
    return Value(Object{{"tag", Value(tag)}, {"capital", Value(List{Number(capital)})}, {"leader", Value(leader)},
        {"territory", Value(Object{{std::to_string(capital), Site(tag, capital, naval)}})},
        {"nap", Value(List{})}, {"incoming_nap", Value(List{})}, {"surrender", Value(List{})},
        {"controlled", Number(1)}, {"unity", Value(List{})}, {"total", Value(0.0)}, {"held", Value(0.0)}});
}

inline Value Army(const char* tag, Integer province, Integer power, Integer divisions)
{
    const Value units(Object{{"power", Number(power)}, {"brigades", Number(3 * divisions)},
        {"divisions", Number(divisions)}, {"formations", Number(divisions)},
        {"fighting_brigades", Number(3 * divisions)}});
    return Value(Object{{"tag", Value(tag)}, {"roster", Value(Object{{std::to_string(province), units}})}});
}

inline Value Head(const char* key, Integer order, Integer province)
{
    return Value(Object{{"key", Value(key)}, {"order", Number(order)}, {"ours", Number(0)}, {"theirs", Number(0)},
        {"area", Value(List{Number(province)})}, {"jurisdiction", Value(List{Number(province)})},
        {"objectives", Value(List{})}});
}

inline Value Objective(Integer province)
{
    return Value(Object{{"province", Number(province)}, {"priority", Number(20)}});
}

inline Object Frame(Integer home = 1861, Integer border = 1920, Integer naval = 0, Integer ours = 999)
{
    const Value land(Object{{"our_power", Number(ours)}, {"land_brigades", Number(3)}, {"division_count", Number(1)}});
    return {{"actor", Value("GER")}, {"major", Value(true)}, {"base", Value(List{})},
        {"now", Number(1935 * 365 * 24)}, {"hours", Number(24)},
        {"days", Value(List{Number(31), Number(28), Number(31), Number(30), Number(31), Number(30),
            Number(31), Number(31), Number(30), Number(31), Number(30), Number(31)})},
        {"owned_vp", Value(0.0)}, {"antagonists", Value(Object{})}, {"land", Value(Object{{"west", land}})},
        {"positions", Value(Object{{"REB", Number(0)}, {"GER", Number(1)}, {"POL", Number(27)}})},
        {"groups", Value(Object{{"axis", Value("fascism")}, {"allies", Value("democracy")}, {"comintern", Value("communism")}})},
        {"preparing", Value(List{})}, {"allies", Value(List{})}, {"master_allies", Value(List{})},
        {"access", Value(List{})}, {"fellows", Value(List{})}, {"partners", Value(List{})},
        {"peers", Value(List{Peer("GER", 1, {Value("axis")}), Peer("POL", 1), Peer("REB", 0)})},
        {"neighbors", Value(List{Neighbor("GER", home, true, naval), Neighbor("POL", border, false)})},
        {"armies", Value(List{Army("GER", home, ours, 1), Army("POL", border, 2400, 2)})},
        {"rebels", Value(List{})}, {"heads", Value(List{Head("west", 1, home)})}};
}

inline void Verify(const Object& result, const std::string& key, Integer ours, Integer theirs, Integer need,
                   bool publish, Integer brigades = 3, Integer divisions = 1)
{
    const auto* entry = result.get(key);
    const auto* row = entry ? std::get_if<Object>(&entry->data) : nullptr;
    if (!row) throw std::runtime_error("missing assessment for " + key);
    const auto check = [&](const char* field, Integer expected) {
        const auto* value = row->get(field);
        const auto* actual = value ? std::get_if<Integer>(&value->data) : nullptr;
        if (!actual || *actual != expected)
            throw std::runtime_error(key + "." + field + " expected " + std::to_string(expected)
                + " got " + (actual ? std::to_string(*actual) : "missing or non-integer"));
    };
    check("our_power", ours);
    check("their_power", theirs);
    check("land_brigades", brigades);
    check("division_count", divisions);
    check("division_need", need);
    if (!row->get("publish") || row->at("publish") != Value(publish))
        throw std::runtime_error(key + ".publish expected " + (publish ? "true" : "false"));
}

inline bool Check(const kernel::FrozenRuntimeCatalog& catalog)
{
    const char* stage = "scheduler";
    try
    {
        const auto* definition = catalog.FindDefinition(kernel::StableMechanismDefinitionId(
            kernel::StableMechanismTypeId("dillen.ai.scheduler"), "dillen.ai.default"));
        if (!definition || definition->algorithm != kernel::StableAlgorithmId("dillen.ai.tick"))
            throw std::runtime_error("missing AI tick");
        const auto* algorithm = catalog.FindAlgorithm(definition->algorithm, definition->algorithmVersion);
        const auto* scripts = catalog.Scripts();
        if (!algorithm || !scripts) throw std::runtime_error("missing AI policy or prepared scripts");

        const auto run = [&](const char* name, const Object& frame) {
            stage = name;
            runtime::AlgorithmExecutionBudget budget(algorithm->executionPolicy);
            const auto charge = [&](std::size_t work) {
                return work <= UINT32_MAX && budget.Consume(static_cast<std::uint32_t>(work));
            };
            Value result;
            std::string message;
            if (!scripts->Invoke("plan_powers", Value(frame), kernel::MechanismValueKind::Object, charge, result, message))
                throw std::runtime_error("plan_powers: " + message);
            const auto& rows = std::get<Object>(result.data);
            if (rows.size() != std::get<List>(frame.at("heads").data).size())
                throw std::runtime_error("unexpected assessment count");
            return rows;
        };

        auto pact = Frame();
        pact["preparing"] = Value(List{Value(Object{{"tag", Value("POL")}})});
        Verify(run("prepared without pact", pact), "west", 999, 2400, 2, true);
        constexpr Integer marchFirst = (1935 * 365 + 59) * 24 + 11;
        constexpr Integer julyFirst = (1935 * 365 + 181) * 24 + 11;
        Row(pact, "neighbors", 1)["nap"] = Value(List{Number(marchFirst)});
        pact["now"] = Number(julyFirst - 1);
        Verify(run("NAP four months minus one hour", pact), "west", 999, 0, 1, false);
        pact["now"] = Number(julyFirst);
        Verify(run("NAP four months exactly", pact), "west", 999, 4800, 4, true);
        pact["now"] = Number(julyFirst + 1);
        Verify(run("NAP four months plus one hour", pact), "west", 999, 4800, 4, true);
        Row(pact, "neighbors", 1)["nap"] = Value(List{});
        Row(pact, "neighbors", 1)["incoming_nap"] = Value(List{Number(marchFirst + 1)});
        pact["now"] = Number(julyFirst);
        Verify(run("incoming NAP still young", pact), "west", 999, 0, 1, false);
        pact["now"] = Number(julyFirst + 1);
        Verify(run("incoming NAP reaches cutoff", pact), "west", 999, 4800, 4, true);
        Row(pact, "peers", 1)["factions"] = Value(List{Value("allies")});
        Row(pact, "neighbors", 1)["leader"] = Value(true);
        Verify(run("leader bonus uses pact weight", pact), "west", 999, 14400, 6, true);

        auto war = Frame();
        war["fellows"] = Value(List{Value("GER")});
        Row(war, "peers", 0)["fellows"] = Value(List{Value("GER")});
        Row(war, "peers", 0)["defenders"] = Value(List{Value("POL")});
        Row(war, "peers", 1)["attackers"] = Value(List{Value("GER")});
        Row(war, "peers", 1)["partners"] = Value(List{Value("POL")});
        Verify(run("enemy at war", war), "west", 999, 2400, 2, true);
        Row(war, "heads", 0)["theirs"] = Number(2000);
        Verify(run("unchanged whole power", war), "west", 999, 2400, 2, false);
        auto leader = war;
        Row(leader, "peers", 1)["factions"] = Value(List{Value("allies")});
        Row(leader, "neighbors", 1)["leader"] = Value(true);
        Verify(run("enemy faction leader capital", leader), "west", 999, 4800, 3, true);

        auto relaxed = Frame();
        Row(relaxed, "neighbors", 1)["surrender"] = Value(List{Value(10.0)});
        Verify(run("surrender exactly ten percent", relaxed), "west", 999, 1200, 1, true);
        Row(relaxed, "neighbors", 1)["surrender"] = Value(List{Value(10.1)});
        Verify(run("both powers below one", relaxed), "west", 999, 600, 1, false);
        auto whole = Frame(1861, 1920, 0, 1000);
        Row(whole, "neighbors", 1)["surrender"] = Value(List{Value(10.1)});
        Verify(run("own power crosses one", whole), "west", 1000, 600, 1, true);

        auto port = Frame(1570, 1675, 8);
        port["access"] = Value(List{Value("POL")});
        Verify(run("major capital naval floor", port), "west", 999, 0, 2, false);
        port["major"] = Value(false);
        port["base"] = Value(List{Value(100.0)});
        Verify(run("base IC exactly 100", port), "west", 999, 0, 1, false);
        port["base"] = Value(List{Value(101.0)});
        Verify(run("base IC above 100", port), "west", 999, 0, 2, false);

        auto focus = Frame();
        focus["allies"] = Value(List{Value("POL")});
        Row(focus, "heads", 0)["objectives"] = Value(List{Objective(1861)});
        Verify(run("alliance alone separates supply regions", focus), "west", 999, 0, 1, false);
        Row(focus, "peers", 1)["masters"] = Value(List{Value("GER")});
        Verify(run("adjacent subject joins focus", focus), "west", 999, 0, 2, false);

        auto areas = war;
        Row(areas, "heads", 0)["theirs"] = Number(0);
        Row(areas, "neighbors", 1)["territory"] = Value(Object{{"1920", Site("POL", 0)}});
        Verify(run("border without supply area", areas), "west", 999, 0, 1, false);
        Row(areas, "neighbors", 1)["territory"] = Value(Object{{"1920", Site("POL", 1920, 0, 199)}});
        Verify(run("front infrastructure below 200", areas), "west", 999, 0, 1, false);
        Row(areas, "neighbors", 1)["territory"] = Value(Object{{"1920", Site("POL", 1920, 0, 200)}});
        Verify(run("front infrastructure at 200", areas), "west", 999, 2400, 2, true);
        Row(areas, "peers", 0)["owns"] = Number(2);
        Row(areas, "neighbors", 0)["controlled"] = Number(2);
        Row(areas, "neighbors", 0)["territory"] = Value(Object{{"1861", Site("GER", 1861)}, {"1921", Site("GER", 1861)}});
        Row(areas, "heads", 0)["jurisdiction"] = Value(List{Number(1861), Number(1921)});
        Row(areas, "heads", 0)["objectives"] = Value(List{Objective(1921), Objective(1920)});
        Verify(run("objective in jurisdiction outside plan area", areas), "west", 999, 2400, 3, true);
        Row(areas, "heads", 0)["jurisdiction"] = Value(List{Number(1861)});
        std::get<List>(areas.at("heads").data).push_back(Head("east", 2, 1921));
        std::get<Object>(areas.at("land").data)["east"] = Value(Object{{"our_power", Number(0)},
            {"land_brigades", Number(0)}, {"division_count", Number(0)}});
        const auto split = run("shared supply area with separate fronts", areas);
        Verify(split, "west", 999, 2400, 2, true);
        Verify(split, "east", 0, 0, 1, false, 0, 0);

        std::cout << "ASSEMBLY_PLAN_FRONTIER_OK" << std::endl;
        return true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_PLAN_FRONTIER_FAILED " << stage << " " << error.what() << std::endl;
        return false;
    }
}

}
