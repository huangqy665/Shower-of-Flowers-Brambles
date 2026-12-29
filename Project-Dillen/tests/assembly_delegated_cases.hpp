#pragma once

#include <algorithm>
#include <cstdint>
#include <exception>
#include <iostream>
#include <map>
#include <memory>
#include <string>
#include <variant>
#include "assembly_automation_cases.hpp"

namespace dillen::tests::assembly_delegated {

using assembly_automation::CheckPlan;
using assembly_automation::Combat;
using assembly_automation::Entity;
using assembly_automation::Formation;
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

inline constexpr auto Hour = "dillen.ai.delegated::hour";

inline Integer Now(const Scenario& state)
{
    return state.Field<Integer>(state.world, "dillen.world.clock", "origin_units")
        + static_cast<Integer>(state.session.Runtime().Query().Tick())
        - state.Field<Integer>(state.world, "dillen.world.clock", "origin_tick");
}

inline void Advance(const Scenario& state)
{
    auto& engine = state.session.Runtime();
    const auto next = Now(state) + 1;
    const auto tick = engine.Query().Tick() + 1;
    const auto result = engine.RunTick(tick);
    Require(result && result.tick == tick && engine.Query().Tick() == tick && Now(state) == next,
        "failed to advance to game hour " + std::to_string(next));
    bool scheduled = false;
    for (const auto& call : engine.LastTickAlgorithms().invocations)
    {
        if (call.algorithm != kernel::StableAlgorithmId("dillen.ai.tick")) continue;
        Require(static_cast<bool>(call), "AI tick at " + std::to_string(next) + " line "
            + std::to_string(call.sourceSpan.begin.line) + ": " + call.message);
        scheduled = true;
    }
    Require(scheduled, "missing AI tick at " + std::to_string(next));
}

inline void CheckAdopted(const Scenario& state, Entity headquarters, Integer since)
{
    const auto& plan = Plan(state, headquarters);
    Require(plan.at("active") == Value(true) && plan.at("plan_build_pending") == Value(false)
        && plan.count("delegated_since") && plan.at("delegated_since") == Value(since),
        "expected delegated HQ " + std::to_string(headquarters.value) + " since " + std::to_string(since));
}

inline void CheckSubordinate(const Scenario& state, Entity corps)
{
    const auto& plan = Plan(state, corps);
    Require(plan.at("active") == Value(true) && !plan.count("delegated_since")
        && !Values(state, corps).count("agent_commitment"), "subordinate plan erased or independently dispatched");
}

template<class SelectQueries>
inline bool Check(host::StandaloneSession& session, const std::map<std::string, Entity>& countries,
    std::uint64_t worldId, const presentation::GuiAssetCatalog& guiAssets,
    const presentation::LocalisationCsvCatalog& localisation, const adapter::GuiCommandRouter&,
    const kernel::AlgorithmExecutionPolicy& policy, const kernel::AlgorithmExecutionPolicy& commandPolicy,
    const Save& opening, const SelectQueries&, const std::shared_ptr<const presentation::gui::GuiConditions>&)
{
    const persistence::RuntimePersistenceService storage;
    auto& engine = session.Runtime();
    const char* stage = "opening";
    bool passed = false;
    try
    {
        Require(static_cast<bool>(storage.Load(engine, opening)), "opening unavailable");
        const auto actor = countries.at("CHC"), opponent = countries.at("CHI");
        const Scenario state{session, actor, Entity{worldId}, policy, commandPolicy};
        const Combat combat{engine, commandPolicy, session, guiAssets, localisation};
        const auto delegated = state.Arguments(actor, {state.world});
        const auto foreign = state.Arguments(opponent, {state.world});
        Require(!state.Eligible(Hour, delegated), "delegation before player initialization");
        state.StartPlayer();
        const auto division = Formation(combat, actor, 5335, "corps");
        const auto corps = state.One(division.unit, Scenario::parent);
        const auto army = state.One(corps, Scenario::parent);
        const auto group = state.One(army, Scenario::parent);
        const auto theatre = state.One(group, Scenario::parent);
        Require(state.Field<std::string>(army, Scenario::node, "kind") == "army"
            && state.Field<std::string>(group, Scenario::node, "kind") == "armygroup"
            && state.Field<std::string>(theatre, Scenario::node, "kind") == "theatre"
            && state.One(corps, Scenario::location) == Province(5335), "CHC opening command chain");
        stage = "district and authorization";
        if (!Values(state, theatre).count("theatre_partition"))
            combat.Apply("dillen.force.theatre::build", state.Arguments(actor, {state.world}));
        const auto& district = std::get<Object>(Values(state, theatre).at("theatre_partition").data);
        const auto& area = std::get<List>(district.at("area").data);
        Require(district.at("status") == Value("ready")
            && std::find(area.begin(), area.end(), Value(combat.Reference(Province(5335)))) != area.end(),
            "CHC division outside the theatre district");
        Require(!state.Field<bool>(actor, "dillen.country.control", "ai")
            && state.Field<bool>(opponent, "dillen.country.control", "ai")
            && !state.Eligible(Hour, delegated) && !state.Eligible(Hour, foreign)
            && !state.Eligible(Toggle, state.Arguments(corps, {opponent}))
            && !state.Eligible(Toggle, state.Arguments(division.unit, {actor})), "unauthorized delegation");

        const auto toggle = [&](Entity headquarters) { combat.Apply(Toggle, state.Arguments(headquarters, {actor})); };
        const auto start = Now(state);
        stage = "corps adoption";
        toggle(corps);
        CheckPlan(state, corps, true);
        Require(!Plan(state, corps).count("delegated_since") && state.Eligible(Hour, delegated)
            && !state.Eligible(Hour, foreign), "corps delegation eligibility");
        combat.Apply(assembly_automation::Objective, state.Arguments(corps, {actor, Province(7404)}));
        {
            Save pending;
            Require(static_cast<bool>(storage.Save(engine, pending)), "save pending corps");
            combat.Apply(Hour, delegated);
            CheckAdopted(state, corps, start);
            Require(Plan(state, corps).at("objectives") == Value(List{assembly_automation::Goal(combat, 7404)})
                && !std::get<List>(Plan(state, corps).at("area").data).empty(),
                "objective did not retain a delegated area");
            Require(!Values(state, corps).count("agent_commitment") && !state.Eligible(Hour, delegated),
                "premature corps dispatch or duplicate hour");
            stage = "scheduled theatre takeover";
            toggle(theatre);
            CheckPlan(state, theatre, true);
            Require(!Plan(state, theatre).count("delegated_since") && !state.Eligible(Hour, delegated),
                "switching HQ reopened the same hour");
            Advance(state);
            CheckAdopted(state, theatre, start + 1);
            CheckSubordinate(state, corps);
            Require(!Values(state, theatre).count("agent_commitment") && !state.Eligible(Hour, delegated),
                "theatre dispatched or repeated on its adoption hour");
            Require(storage.Load(engine, pending) && Now(state) == start, "restore pending corps");
            stage = "scheduled corps dispatch";
            Advance(state);
            CheckAdopted(state, corps, start + 1);
            Advance(state);
            const auto* receipt = Values(state, corps).get("agent_commitment");
            Require(receipt && std::get<Object>(receipt->data).at("hour") == Value(start + 2)
                && !Values(state, theatre).count("agent_commitment"), "corps dispatch escaped the delegated chain");
            Require(storage.Load(engine, pending) && Now(state) == start, "restore after corps dispatch");
        }

        stage = "highest active HQ";
        toggle(theatre);
        CheckPlan(state, theatre, true);
        CheckPlan(state, corps, true);
        Require(state.Eligible(Hour, delegated), "pending theatre not eligible");
        combat.Apply(Hour, delegated);
        CheckAdopted(state, theatre, start);
        CheckSubordinate(state, corps);
        Require(!Values(state, theatre).count("agent_commitment"), "theatre dispatched before next hour");
        const auto assessment = std::get<Object>(Values(state, theatre).at("plan_assessment").data);
        Require(assessment.count("our_power") && assessment.count("their_power")
            && assessment.count("land_brigades") && assessment.count("division_need")
            && !Values(state, corps).count("plan_assessment") && !Values(state, theatre).count("plan_aircraft"),
            "adoption missed or misdirected the theatre assessment");
        stage = "delegation reload";
        {
            Save active, restored;
            Require(storage.Save(engine, active) && active != opening && storage.Load(engine, active)
                && storage.Save(engine, restored) && active == restored, "delegated save round trip");
        }
        CheckAdopted(state, theatre, start);
        CheckSubordinate(state, corps);
        Require(Now(state) == start && !state.Eligible(Hour, delegated), "reload reopened the adoption hour");
        stage = "scheduled full pass";
        Advance(state);
        CheckAdopted(state, theatre, start);
        CheckSubordinate(state, corps);
        Require(Values(state, theatre).at("plan_assessment") == Value(assessment)
            && Values(state, theatre).count("plan_aircraft") && !Values(state, corps).count("plan_aircraft"),
            "the first full pass omitted or misdirected aircraft demand");
        const auto committed = Now(state);
        const auto* commitment = Values(state, theatre).get("agent_commitment");
        Require(commitment && std::get<Object>(commitment->data).at("hour") == Value(committed)
            && !state.Eligible(Hour, delegated), "AI tick did not dispatch the delegated theatre exactly once");

        stage = "release and next hour";
        for (const auto headquarters : {theatre, corps})
        {
            toggle(headquarters);
            CheckPlan(state, headquarters, false);
            Require(!Plan(state, headquarters).count("delegated_since"), "release retained delegation");
        }
        Advance(state);
        Require(!state.Eligible(Hour, delegated) && !state.Eligible(Hour, foreign), "delegation eligible after release");
        for (const auto headquarters : {theatre, corps})
        {
            const auto& plan = Plan(state, headquarters);
            const auto* last = Values(state, headquarters).get("agent_commitment");
            Require(plan.at("active") == Value(false) && !plan.count("delegated_since")
                && !last && !Values(state, headquarters).count("air_intelligence")
                && !Values(state, headquarters).count("plan_assessment")
                && !Values(state, headquarters).count("plan_aircraft"), "released HQ retained an AI commitment");
        }
        passed = true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_DELEGATED_FAILED " << stage << ": " << error.what() << std::endl;
    }
    catch (...)
    {
        std::cerr << "ASSEMBLY_DELEGATED_FAILED " << stage << ": unexpected exception" << std::endl;
    }
    Save restoredOpening;
    if (!storage.Load(engine, opening) || !storage.Save(engine, restoredOpening) || restoredOpening != opening)
    {
        std::cerr << "ASSEMBLY_DELEGATED_RESTORE_FAILED" << std::endl;
        return false;
    }
    if (passed)
        std::cout << "ASSEMBLY_DELEGATED corps=ok area=ok assessment=ok aircraft=ok subordinate_orders=ok highest=ok takeover=ok hourly=ok reload=ok release=ok eligibility=ok" << std::endl;
    return passed;
}

}
