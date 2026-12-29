#pragma once

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <variant>
#include "assembly_combat_acceptance.hpp"
#include "assembly_military_operations_cases.hpp"

namespace dillen::tests::assembly_automation {

using assembly_military_operations::Assets;
using assembly_military_operations::Entity;
using assembly_military_operations::Integer;
using assembly_military_operations::Panel;
using assembly_military_operations::Require;
using assembly_military_operations::Save;
using assembly_military_operations::Scenario;
using assembly_military_operations::Value;
using Object = Value::Object;
using List = Value::List;
using Combat = assembly_combat::Scenario;

inline constexpr auto Toggle = "dillen.assembly.automation::toggle";
inline constexpr auto Objective = "dillen.assembly.automation::objective";
inline constexpr auto Axis = "dillen.assembly.automation::axis";
inline constexpr auto Checkbox = "military.automation.toggle";

template<class SelectQueries>
inline Assets Bindings(host::StandaloneSession& session, const SelectQueries& selectQueries)
{
    const std::set<std::string> wanted{"app.idle", "app.world", "app.command", "session.world",
        "session.selected_province", "military.roster", "military.detail", "military.aggression",
        "military.land", "military.automation", "military.objectives", "military.objective_names",
        "military.objective_count"};
    Assets result;
    bool mapActions = false;
    for (const auto& asset : session.PresentationAssets())
    {
        if (asset.canonicalName == "dillen.assembly.map.desktop")
        {
            mapActions = asset.properties.at("secondary_action") == "military.move"
                && asset.properties.at("secondary_shift_action") == "military.shift_move"
                && asset.properties.at("secondary_ctrl_action") == "military.tactical.open"
                && asset.properties.at("secondary_group_action") == "military.group_order";
        }
        else if (asset.kind == "gui_query_binding")
            selectQueries(asset, [&](const auto& query) { return wanted.count(query.name) != 0; }, result);
        else if (asset.canonicalName == "dillen.assembly.military.subjects"
              || asset.canonicalName == "dillen.assembly.session.subjects")
        {
            auto subjects = asset;
            subjects.content.erase(std::remove_if(subjects.content.begin(), subjects.content.end(), [](const auto& entry) {
                return std::none_of(entry.children.begin(), entry.children.end(), [](const auto& property) {
                    return property.key == "name" && (property.value == "military.unit" || property.value == "province");
                });
            }), subjects.content.end());
            result.push_back(std::move(subjects));
        }
        else if (asset.canonicalName == "dillen.assembly.military.automation_text"
              || asset.canonicalName == "dillen.assembly.military.text")
            result.push_back(asset);
    }
    Require(mapActions, "desktop secondary action declarations");
    return result;
}

inline Entity Province(Integer source)
{
    return kernel::StableEntityId(kernel::StableEntityDefinitionId(kernel::StableEntityTypeId("dillen.map.region"),
        "dillen.map.region_" + std::to_string(source)));
}

inline const Object& Values(const Scenario& state, Entity unit)
{
    return state.Field<Object>(unit, Scenario::node, "values");
}

inline const Object& Plan(const Scenario& state, Entity unit)
{
    return std::get<Object>(Values(state, unit).at("plan").data);
}

inline void CheckPlan(const Scenario& state, Entity unit, bool active)
{
    const auto& plan = Plan(state, unit);
    Require(plan.at("active") == Value(active) && plan.at("stance") == Value(Integer{2})
        && plan.at("air_stance") == Value(Integer{1}) && plan.at("naval_stance") == Value(Integer{1})
        && plan.at("plan_build_pending") == Value(active), "defensive plan state");
    if (active) return;
    for (const auto* key : {"area", "objectives", "path", "path2"})
        Require(std::get<List>(plan.at(key).data).empty(), std::string("release retained ") + key);
    for (const auto* key : {"our_power", "their_power", "embark", "debark"})
        Require(plan.at(key) == Value(Integer{0}), std::string("release retained ") + key);
    Require(std::get<Object>(plan.at("min").data).empty(), "release retained minimum forces");
}

inline Value Goal(const Combat& combat, Integer source, Integer priority = 400, bool hold = true)
{
    return Value(Object{{"province", Value(combat.Reference(Province(source)))},
        {"priority", Value(priority)}, {"hold", Value(hold)}});
}

inline void Select(Panel& panel, Entity unit, Integer province = 0)
{
    panel.data.Set("military.selected", std::to_string(unit.value));
    panel.data.Set("province.selected_source_id", province);
    panel.Publish();
    Require(panel.queries.Subjects().at("military.unit").id == unit.value
        && panel.data.ResolveBool("military.automation.available"), "military automation projection");
    if (province)
        Require(panel.queries.Subjects().at("province").id == Province(province).value
            && panel.data.ResolveNumber("military.automation.source_id") == static_cast<double>(province), "stale target");
}

inline void RightClick(Panel& panel, bool shift, bool commit)
{
    presentation::gui::GuiActionContext event;
    event.action = shift ? "military.shift_move" : "military.move";
    event.functionName = event.action;
    event.phase = "click";
    panel.Dispatch(event, commit, false);
}

inline assembly_combat::Division Formation(const Combat& combat, Entity country, Integer province, const char* parent)
{
    for (const auto& division : combat.Roster(country))
    {
        const auto higher = combat.Related(division.unit, Scenario::parent);
        const auto places = combat.Related(division.unit, Scenario::location);
        if (higher.size() == 1 && places.size() == 1 && places.front() == Province(province)
            && combat.Field<std::string>(higher.front(), Scenario::node, "kind") == parent)
            return division;
    }
    throw std::runtime_error("opening formation at " + std::to_string(province));
}

inline void CheckTargets(Panel& panel, const Combat& combat, Entity corps, Entity foreign)
{
    const auto& state = panel.scenario;
    const auto actor = state.country;
    const auto route = state.Field<List>(corps, "dillen.force.movement", "route");
    const auto order = state.Field<std::string>(corps, "dillen.force.movement", "status");
    panel.RequireScheduled("dillen.assembly.military.automation");
    panel.CheckButton(Checkbox, "automate_checkbox", true, 1);
    Require(!state.Eligible(Toggle, state.Arguments(corps, {foreign}))
        && !state.Eligible(Objective, state.Arguments(corps, {actor, Province(7410)})), "foreign or inactive plan access");
    panel.Click("single_unitpanel", Checkbox, true);
    CheckPlan(state, corps, true);
    panel.CheckButton(Checkbox, "automate_checkbox", true, 2);
    Require(panel.data.ResolveBool("military.automation.own") && panel.data.ResolveBool("military.automation.under_ai")
        && !panel.data.ResolveBool("military.aggression.available")
        && !state.Eligible(Objective, state.Arguments(corps, {foreign, Province(7410)})), "automation ownership");
    Select(panel, corps, 7404);
    Require(panel.data.ResolveBool("military.automation.can_objective") && !panel.data.ResolveBool("military.automation.can_axis"),
        "one-level infrastructure should not bar an objective or allow an axis");
    RightClick(panel, false, true);
    Require(Plan(state, corps).at("objectives") == Value(List{Goal(combat, 7404)}), "hand-placed objective terms");
    Select(panel, corps, 7410);
    RightClick(panel, false, true);
    Require(Plan(state, corps).at("objectives") == Value(List{Goal(combat, 7404), Goal(combat, 7410)})
        && panel.data.ResolveNumber("military.objective_count") == 2, "objective append order");
    panel.Click("single_unitpanel", "military.automation.objective_click", true);
    Require(Plan(state, corps).at("objectives") == Value(List{Goal(combat, 7404)}), "objective button did not remove selection");
    Select(panel, corps, 7398);
    Require(panel.data.ResolveBool("military.automation.can_axis"), "CHC axis 5335-7410-7398");
    RightClick(panel, true, true);
    const auto directed = Plan(state, corps);
    Require(directed.at("path") == Value(List{Value(combat.Reference(Province(7410))), Value(combat.Reference(Province(7398)))})
        && directed.at("path2") == Value(List{}) && directed.at("objectives") == Value(List{Goal(combat, 7404)}),
        "axis waypoints, empty second path or objective independence");
    Select(panel, corps, 7404);
    RightClick(panel, true, false);
    Require(Plan(state, corps) == directed && panel.data.ResolveNumber("military.declined_region") == 0,
        "unreachable axis changed the plan or marked a move");
    Select(panel, corps, 5335);
    RightClick(panel, true, true);
    Require(Plan(state, corps).at("path") == Value(List{}), "axis to present position must be empty");
    Select(panel, corps, 7398);
    RightClick(panel, true, true);
    Require(Plan(state, corps) == directed && state.One(corps, Scenario::location) == Province(5335)
        && state.Field<List>(corps, "dillen.force.movement", "route") == route
        && state.Field<std::string>(corps, "dillen.force.movement", "status") == order, "plan edited movement");
}

inline void CheckHierarchy(Panel& panel, const Combat& combat, Entity corps, Entity army, Entity group, Entity theatre)
{
    const auto& state = panel.scenario;
    const auto actor = state.country;
    const auto retained = Plan(state, corps);
    for (const auto higher : {army, group})
    {
        Select(panel, higher);
        panel.CheckButton(Checkbox, "automate_checkbox", true, 1);
        panel.Click("single_unitpanel", Checkbox, true);
        CheckPlan(state, higher, true);
    }
    Select(panel, corps, 7410);
    panel.CheckButton(Checkbox, "automate_checkbox", false, 2);
    Require(panel.data.ResolveBool("military.automation.above") && panel.data.ResolveBool("military.automation.under_ai")
        && !panel.data.ResolveBool("military.automation.own") && !panel.data.ResolveBool("military.automation.can_toggle")
        && !state.Eligible(Objective, state.Arguments(corps, {actor, Province(7410)}))
        && !state.Eligible(Axis, state.Arguments(corps, {actor, Province(7410)})), "higher agent did not block lower HQ");
    for (const bool shift : {false, true})
    {
        RightClick(panel, shift, false);
        Require(panel.data.ResolveNumber("military.declined_region") == 7410 && Plan(state, corps) == retained,
            "higher agent let through map order");
    }
    combat.Apply(Toggle, state.Arguments(corps, {actor}));
    CheckPlan(state, group, false);
    CheckPlan(state, army, true);
    Require(Plan(state, corps) == retained, "highest release erased subordinate plan");
    Select(panel, army);
    panel.Click("single_unitpanel", Checkbox, true);
    CheckPlan(state, army, false);
    Select(panel, corps);
    Require(panel.data.ResolveBool("military.automation.own") && Plan(state, corps) == retained,
        "uncovered lower headquarters did not resume");

    Select(panel, theatre);
    const auto partition = Values(state, theatre).at("theatre_partition");
    Require(std::get<Object>(partition.data).at("status") == Value("ready"), "unassigned CHC theatre");
    panel.Click("single_unitpanel", Checkbox, true);
    CheckPlan(state, theatre, true);
    Require(Plan(state, theatre).at("area") == std::get<Object>(partition.data).at("area"), "theatre area lost");
    auto arguments = state.Arguments(actor, {});
    const auto keep = Goal(combat, 7398, 23, false);
    arguments.inputs["request"] = Value(Object{{"headquarters", Value(combat.Reference(theatre))},
        {"objectives", Value(List{Goal(combat, 7410, 9, false), keep, Goal(combat, 7410)})}});
    combat.Apply("dillen.assembly.theatre::set_plan_objectives", arguments);
    Select(panel, theatre, 7410);
    RightClick(panel, false, true);
    Require(Plan(state, theatre).at("objectives") == Value(List{keep}), "remove-all lost a different objective or its terms");
    panel.Click("single_unitpanel", Checkbox, true);
    CheckPlan(state, theatre, false);
    Require(Values(state, theatre).at("theatre_partition") == partition && Plan(state, corps) == retained,
        "theatre release damaged jurisdiction or lower plans");
}

template<class SelectQueries>
inline bool Check(host::StandaloneSession& session, const std::map<std::string, Entity>& countries,
    std::uint64_t worldId, const presentation::GuiAssetCatalog& guiAssets,
    const presentation::LocalisationCsvCatalog& localisation, const adapter::GuiCommandRouter& commands,
    const kernel::AlgorithmExecutionPolicy& policy, const kernel::AlgorithmExecutionPolicy& commandPolicy,
    const Save& opening, const SelectQueries& selectQueries, const std::shared_ptr<const presentation::gui::GuiConditions>& preparedExpressions)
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
        state.StartPlayer();
        const auto division = Formation(combat, actor, 5335, "corps");
        const auto corps = state.One(division.unit, Scenario::parent);
        const auto army = state.One(corps, Scenario::parent);
        const auto group = state.One(army, Scenario::parent);
        const auto theatre = state.One(group, Scenario::parent);
        Require(state.Field<std::string>(army, Scenario::node, "kind") == "army"
            && state.Field<std::string>(group, Scenario::node, "kind") == "armygroup"
            && state.Field<std::string>(theatre, Scenario::node, "kind") == "theatre"
            && state.One(corps, Scenario::location) == Province(5335)
            && !state.Eligible(Toggle, state.Arguments(division.unit, {actor})), "CHC hierarchy or eligibility");
        if (!Values(state, theatre).count("theatre_partition"))
        {
            Require(!state.Eligible(Toggle, state.Arguments(theatre, {actor})), "theatre without a district");
            combat.Apply("dillen.force.theatre::build", state.Arguments(actor, {state.world}));
        }
        const auto bindings = Bindings(session, selectQueries);
        stage = "objectives and axis";
        {
            Panel panel(state, guiAssets, localisation, commands, bindings, preparedExpressions, corps);
            CheckTargets(panel, combat, corps, opponent);
        }
        stage = "active plan reload";
        const auto before = Plan(state, corps);
        Save active, restored;
        Require(storage.Save(engine, active) && active != opening && storage.Load(engine, active)
            && storage.Save(engine, restored) && active == restored && Plan(state, corps) == before, "active plan round trip");
        stage = "highest headquarters";
        {
            Panel panel(state, guiAssets, localisation, commands, bindings, preparedExpressions, corps);
            CheckHierarchy(panel, combat, corps, army, group, theatre);
        }
        stage = "subordinate in combat";
        const auto defence = Formation(combat, opponent, 7209, "theatre");
        const auto battlefield = Province(5540);
        Require(combat.EmptyLand(battlefield), "opening battlefield 5540");
        kernel::WorldTransaction undo;
        combat.Position(division, defence, battlefield, undo);
        combat.Apply("dillen.combat::land", state.Arguments(division.unit, {actor, defence.unit, state.world}));
        {
            Panel panel(state, guiAssets, localisation, commands, bindings, preparedExpressions, division.unit);
            Require(panel.data.ResolveBool("military.automation.fighting") && panel.data.ResolveBool("military.automation.above"),
                "fighting subordinate not identified");
            Select(panel, corps, 7410);
            Require(!panel.data.ResolveBool("military.automation.fighting") && panel.data.ResolveBool("military.automation.can_axis"),
                "subordinate battle blocked headquarters axis");
            RightClick(panel, true, true);
            Require(Plan(state, corps).at("path") == Value(List{Value(combat.Reference(Province(7410)))})
                && Plan(state, corps).at("objectives") == before.at("objectives"), "shift toggled a goal during subordinate battle");
        }
        stage = "release and manual move";
        Require(static_cast<bool>(storage.Load(engine, active)), "restore active corps");
        {
            Panel panel(state, guiAssets, localisation, commands, bindings, preparedExpressions, corps);
            panel.Click("single_unitpanel", Checkbox, true);
            CheckPlan(state, corps, false);
            Require(panel.data.ResolveBool("military.aggression.available") && !panel.data.ResolveBool("military.automation.under_ai"),
                "manual controls not restored");
            Select(panel, division.unit, 7410);
            Require(!panel.data.ResolveBool("military.automation.above") && panel.data.ResolveBool("military.land.move"),
                "released division cannot move");
            RightClick(panel, true, true);
            Require(!state.Field<List>(division.unit, "dillen.force.movement", "route").empty(),
                "manual shift did not reach ordinary movement");
        }
        passed = true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_AUTOMATION_FAILED " << stage << ": " << error.what() << std::endl;
    }
    catch (...)
    {
        std::cerr << "ASSEMBLY_AUTOMATION_FAILED " << stage << ": unexpected exception" << std::endl;
    }
    Save restoredOpening;
    if (!storage.Load(engine, opening) || !storage.Save(engine, restoredOpening) || restoredOpening != opening)
    {
        std::cerr << "ASSEMBLY_AUTOMATION_RESTORE_FAILED" << std::endl;
        return false;
    }
    if (passed)
        std::cout << "ASSEMBLY_AUTOMATION highest=ok objectives=ok axis=ok subordinate_battle=ok manual=ok reload=ok" << std::endl;
    return passed;
}

}
