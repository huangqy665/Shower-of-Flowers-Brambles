#pragma once

#include "assembly_military_operations_cases.hpp"

namespace dillen::tests::assembly_victory {

using assembly_military_operations::Entity;
using assembly_military_operations::Integer;
using assembly_military_operations::Require;
using assembly_military_operations::Save;
using assembly_military_operations::Scenario;
using assembly_military_operations::Value;

inline const Value::Object& Object(const Value::Object& value, const char* key)
{
    return std::get<Value::Object>(value.at(key).data);
}

inline bool Check(const Scenario& state, Entity member, const Save& opening)
{
    auto& engine = state.session.Runtime();
    const persistence::RuntimePersistenceService storage;
    constexpr auto program = "dillen.faction.victory::select";
    const auto ledger = [&]() -> const Value::Object& {
        return state.Field<Value::Object>(state.world, "dillen.world.victory", "state");
    };
    const auto choose = [&](Entity leader, const char* faction, Value::List picks, bool allowed) {
        auto arguments = state.Arguments(state.world, {leader});
        arguments.inputs["choices"] = Value(Value::Object{{"faction", Value(faction)}, {"keys", Value(std::move(picks))}});
        const auto revision = engine.Query().Revision();
        Require(state.Eligible(program, arguments) == allowed, "precondition mismatch for " + std::string(faction));
        const auto result = engine.ApplyContextProgram(kernel::StableContextProgramId(program), std::nullopt,
            arguments, engine.Query().Tick(), state.commandPolicy);
        Require(static_cast<bool>(result) == allowed && (engine.Query().Revision() != revision) == allowed,
            "selection commit: " + result.precondition.message + " " + result.effects.message);
    };
    bool passed = false;
    try
    {
        const auto original = Object(ledger(), "chosen");
        const auto count = static_cast<std::size_t>(std::get<Integer>(ledger().at("number").data));
        Require(count > 0 && original.size() == 3, "missing faction choices");
        for (const auto& entry : original)
            Require(std::get<Value::Object>(entry.second.data).size() == count, "default count: " + entry.first);
        const auto day = std::get<Integer>(ledger().at("day").data);
        const Value custom("allied_france");
        choose(member, "allies", {custom}, false);
        choose(state.country, "axis", {Value("axis_spain")}, false);
        choose(state.country, "allies", {Value("axis_spain")}, false);
        choose(state.country, "allies", {custom, custom}, false);
        choose(state.country, "allies", {}, true);
        Require(Object(Object(ledger(), "chosen"), "allies").size() == count, "empty selection not fitted");
        Value::List selected;
        for (const auto& entry : Object(original, "allies")) selected.push_back(Value(entry.first));
        Require(Object(original, "allies").find("allied_france") == Object(original, "allies").end(),
            "custom goal already chosen");
        const auto replaced = std::get<std::string>(selected.back().data);
        selected.push_back(custom);
        choose(state.country, "allies", selected, true);
        Require(Object(Object(ledger(), "chosen"), "allies").size() == count, "oversized selection not fitted");
        selected.pop_back();
        selected.back() = custom;
        choose(state.country, "allies", selected, true);
        const auto choices = Object(ledger(), "chosen");
        const auto& allies = Object(choices, "allies");
        Require(choices.at("axis") == original.at("axis") && choices.at("comintern") == original.at("comintern")
            && allies.size() == count && allies.at("allied_france") == Value(true) && allies.find(replaced) == allies.end(),
            "exact selection changed foreign or unselected goals");
        Save selectedOpening;
        Require(static_cast<bool>(storage.Save(engine, selectedOpening)), "save selected opening");
        const auto verifyDay = [&](bool started) {
            state.Day();
            const auto after = ledger();
            Require(state.Field<Integer>(state.world, "dillen.map.intelligence", "last_day") == day + 1,
                "day reports did not publish intelligence and victory together");
            const auto& held = Object(Object(after, "held"), "allies");
            const auto& dates = Object(Object(after, "dates"), "allies");
            const auto achieved = std::count_if(held.begin(), held.end(), [](const auto& pair) { return pair.second == Value(true); });
            Require(Object(after, "chosen") == choices && after.at("day") == Value(day + 1)
                && held.size() == count && held.at("allied_france") == Value(true)
                && std::get<Integer>(dates.at("allied_france").data) > 0
                && Object(after, "totals").at("allies") == Value(static_cast<Integer>(achieved)),
                "daily holders, dates or totals do not match selection");
            Save saved;
            Require(storage.Save(engine, saved) && storage.Load(engine, saved) && ledger() == after,
                "victory save/reload lost the ledger");
            choose(state.country, "allies", selected, false);
            std::cout << "ASSEMBLY_VICTORY chosen=" << count << " ai=" << (started ? "on" : "off") << " achieved=" << achieved
                << " custom=allied_france dates=ok rejected=ok reload=ok" << std::endl;
        };
        verifyDay(false);
        Require(static_cast<bool>(storage.Load(engine, selectedOpening)), "restore selected opening");
        state.StartPlayer();
        choose(state.country, "allies", selected, false);
        verifyDay(true);
        passed = true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_VICTORY_FAILED " << error.what() << std::endl;
    }
    return storage.Load(engine, opening) && passed;
}

}
