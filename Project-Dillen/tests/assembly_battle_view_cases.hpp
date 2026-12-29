#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>
#include "assembly_air_conditions_cases.hpp"
#include "gui_query_publisher.hpp"

namespace dillen::tests::assembly_battle_view {

namespace gui = presentation::gui;
using assembly_air_conditions::Countries;
using assembly_air_conditions::Entity;
using assembly_air_conditions::Integer;
using assembly_air_conditions::List;
using assembly_air_conditions::Object;
using assembly_air_conditions::Read;
using assembly_air_conditions::Reference;
using assembly_air_conditions::Require;
using assembly_air_conditions::Save;
using assembly_air_conditions::Scenario;
using Air = assembly_air_conditions::Cases;

inline const gui::GuiDataValue& Cell(const gui::GuiListItem& row, const std::string& field)
{
    const auto* value = row.Find(field);
    Require(value != nullptr, "missing " + field + " on row " + std::to_string(row.id));
    return *value;
}

struct Panel
{
    const host::StandaloneSession& session;
    const Scenario& state;
    adapter::GuiQueryPublisher queries;
    gui::GuiDataRegistry data;

    Panel(const host::StandaloneSession& source, const Scenario& scenario) : session(source), state(scenario)
    {
        std::vector<presentation_contract::PresentationAsset> assets;
        for (const auto& asset : session.PresentationAssets())
            if (asset.canonicalName == "dillen.assembly.map.contacts"
                || asset.canonicalName == "dillen.assembly.military.battle_scores"
                || asset.canonicalName == "dillen.assembly.military.battle_selection"
                || asset.canonicalName == "dillen.assembly.military.battle_detail")
                assets.push_back(asset);
        std::string message;
        if (!queries.Bind(assets, session.Catalog(), message)) throw std::runtime_error(message);
    }

    void Publish(Entity viewer)
    {
        queries.Publish(state.engine.Query(), state.engine.Catalog(),
            {{"player", {kernel::QuerySubjectKind::Entity, viewer.value}}}, data, state.policy, {}, &session.StaticDefinitions());
        for (const auto& [name, result] : queries.Results())
            Require(result || (result.items.empty() && (result.status == runtime::QueryEvaluationStatus::Empty
                || result.status == runtime::QueryEvaluationStatus::Missing)),
                name + " line " + std::to_string(result.span.begin.line) + ": " + result.message);
    }

    std::size_t Rows(const char* name) const
    {
        const auto* list = data.FindList(name);
        return list ? list->items.size() : 0;
    }

    const gui::GuiListModel& Units() const
    {
        const auto* units = data.FindList("military.battle_units");
        Require(units != nullptr, "missing battle roster");
        return *units;
    }

    std::size_t Roster(Entity battle) const
    {
        const auto& units = Units().items;
        return std::count_if(units.begin(), units.end(), [&](const auto& row) {
            return gui::GuiDataValueToText(Cell(row, "battle_id")) == std::to_string(battle.value);
        });
    }

    void Part(Entity battle, Entity part, const std::string& side, bool naval) const
    {
        const auto& values = state.Field<Object>(part, Air::node, "values");
        const auto* model = state.DefinitionField(Read<Reference>(values, "type"), "source_key");
        const auto label = side + " part=" + std::to_string(part.value);
        Require(model && state.Related(part, Air::membership, true) == std::vector<Entity>{battle}, label + " not engaged");
        const auto& type = std::get<std::string>(model->data);
        const auto name = values.get("name") ? Read<std::string>(values, "name") : std::string{};
        const auto* row = data.FindStableListItem("military.battle.parts", part.value);
        Require(row && gui::GuiDataValueToText(Cell(*row, "id")) == std::to_string(part.value)
            && gui::GuiDataValueToText(Cell(*row, "side")) == side
            && gui::GuiDataValueToText(Cell(*row, "row_kind")) == "part"
            && gui::GuiDataValueToText(Cell(*row, "identity")) == type
            && gui::GuiDataValueToText(Cell(*row, "unit_type")) == type
            && gui::GuiDataValueToText(Cell(*row, "name")) == (name.empty() ? type : name)
            && gui::GuiDataValueToNumber(Cell(*row, "organisation")) == state.Field<double>(part, Scenario::military, "organisation"),
            label + " missing or misidentified");
        if (naval)
        {
            const auto targets = state.Related(part, "dillen.force.fire_target");
            const bool aimed = !targets.empty() && state.Related(targets.front(), Air::membership, true) == std::vector<Entity>{battle};
            Require(gui::GuiDataValueToNumber(Cell(*row, "left_frame")) == (aimed ? 2 : 1)
                && gui::GuiDataValueToNumber(Cell(*row, "right_frame")) == (aimed ? 1 : 2), label + " ship target frame");
        }
        else
        {
            const auto* wing = data.FindStableListItem("military.battle.air_rows", part.value);
            Require(wing && *wing == *row, label + " wing list lost or changed the part row");
        }
    }

    std::size_t Side(Entity battle, Entity viewer, const gui::GuiListItem& record, const std::string& side, bool naval) const
    {
        const auto owner = state.Field<Reference>(battle, Air::air, (side + "_owner").c_str());
        const auto& tag = state.Field<std::string>(Entity{owner.value}, "dillen.country.identity", "source_tag");
        const auto groups = state.Related(battle, ("dillen.battle." + side).c_str());
        Require(!groups.empty() && gui::GuiDataValueToText(Cell(record, side + "_tag")) == tag
            && data.ResolveText("military.battle.view." + side + "_tag") == tag
            && gui::GuiDataValueToText(Cell(record, side + "_count")) == std::to_string(groups.size()), side + " header");
        const auto& ledger = state.Field<List>(battle, Air::ledger, "participants");
        const auto& units = Units().items;
        std::map<std::uint64_t, Integer> arrivals;
        for (const auto group : groups)
        {
            const auto unit = std::find_if(units.begin(), units.end(), [&](const auto& row) {
                return gui::GuiDataValueToText(Cell(row, "battle_id")) == std::to_string(battle.value)
                    && gui::GuiDataValueToText(Cell(row, "id")) == std::to_string(group.value);
            });
            Require(unit != units.end() && unit->id && gui::GuiDataValueToText(Cell(*unit, "side")) == side
                && gui::GuiDataValueToText(Cell(*unit, "tag")) == tag, side + " formation=" + std::to_string(group.value));
            const auto* pair = queries.FindValue("military.battle_units", unit->id, "pair");
            Require(pair && std::get<Integer>(pair->data) > 0 && static_cast<std::uint64_t>(std::get<Integer>(pair->data)) == unit->id,
                side + " wrong battle/formation row key");
            const auto* contact = data.FindStableListItem("military.contacts", group.value);
            const bool known = owner.value == viewer.value || (contact && gui::GuiDataValueToNumber(Cell(*contact, "intel")) >= 3);
            const auto emblem = gui::GuiDataValueToText(Cell(*unit, "unit_type"));
            Require(!emblem.empty() && (emblem != "unknown") == known, side + " wrong formation emblem visibility");
            const auto index = std::get<Integer>(Cell(*unit, "participant_index"));
            const auto* key = state.FindField(group, Air::node, "key");
            Require(key && index >= 0 && static_cast<std::size_t>(index) < ledger.size()
                && std::get<Object>(ledger[static_cast<std::size_t>(index)].data).at("source_key") == *key,
                side + " participant index mismatch");
            if (naval)
            {
                const auto& work = state.Field<Object>(group, Scenario::combat, "work");
                Require(data.Find("military.battle.positioning." + side)
                    && data.ResolveNumber("military.battle.positioning." + side) == Read<double>(work, "position"),
                    side + " naval positioning");
            }
            for (const auto part : state.Related(group, "dillen.force.parent", true))
            {
                Part(battle, part, side, naval);
                Require(arrivals.emplace(part.value, index).second, side + " duplicate part");
            }
        }
        const auto checkOrder = [&](const std::string& source) {
            const auto* rows = data.FindList(source);
            Require(rows != nullptr, "missing " + source);
            Integer previous = -1;
            for (const auto& row : rows->items)
            {
                if (gui::GuiDataValueToText(Cell(row, "side")) != side) continue;
                const auto current = arrivals.at(row.id);
                Require(current >= previous, source + " " + side + " reinforcement out of order at " + std::to_string(row.id));
                previous = current;
            }
        };
        checkOrder("military.battle.parts");
        if (!naval) checkOrder("military.battle.air_rows");
        Require(!arrivals.empty() && data.ResolveText("military.battle.totals." + side + "_parts") == std::to_string(arrivals.size()),
            side + " ship or wing count");
        return arrivals.size();
    }

    void Inspect(Entity battle, Entity zone, const std::string& domain, const Countries& countries)
    {
        const bool naval = domain == "naval";
        const auto hours = state.Field<Integer>(battle, Air::status, "hours");
        const auto source = std::to_string(state.Field<Integer>(zone, Scenario::geography, "source_id"));
        Require(state.Field<std::string>(battle, Air::status, "status") == "sea_air_active"
            && state.Field<std::string>(battle, Air::air, "phase") == "engaged"
            && state.Field<std::string>(battle, Air::air, "domain") == domain
            && state.Related(battle, "dillen.battle.field") == std::vector<Entity>{zone}, "wrong active " + domain + " encounter");
        const Entity attacker{state.Field<Reference>(battle, Air::air, "attacker_owner").value};
        const Entity defender{state.Field<Reference>(battle, Air::air, "defender_owner").value};
        const auto outsider = std::find_if(countries.begin(), countries.end(), [&](const auto& entry) {
            return entry.second != attacker && entry.second != defender
                && state.Field<bool>(entry.second, "dillen.country.lifecycle", "active");
        });
        Require(attacker != defender && outsider != countries.end(), "missing independent observer");
        data.Set("military.battle.selected", std::to_string(battle.value));
        for (const auto viewer : {attacker, defender})
        {
            Publish(viewer);
            const auto* record = data.FindStableListItem("military.battles", battle.value);
            Require(record && !gui::GuiDataValueToBool(Cell(*record, "has_marker"))
                && gui::GuiDataValueToBool(Cell(*record, "defends")) == (viewer == defender)
                && data.ResolveBool("military.fight.available") && data.ResolveBool("military.battle.view.available")
                && data.ResolveText("military.battle.view.id") == std::to_string(battle.value)
                && data.ResolveText("military.battle.view.source_id") == source
                && data.ResolveText("military.battle.view.hours") == std::to_string(hours)
                && data.ResolveText("military.battle.view.domain") == domain
                && data.Find("military.battle.view.bombing") && !data.ResolveBool("military.battle.view.bombing"),
                domain + " battle selection or visibility for " + std::to_string(viewer.value));
            const auto score = gui::GuiDataValueToNumber(Cell(*record, "score"));
            Require(score >= 0 && score <= 100 && score == std::floor(gui::GuiDataValueToNumber(Cell(*record, "attacker_share_milli")) / 10)
                && data.Find("military.battle.view.progress")
                && std::abs(data.ResolveNumber("military.battle.view.progress") - score / 100) < 1e-8, domain + " progress");
            const auto retreat = state.Predicate("dillen.assembly.battle::retreat", state.Arguments(battle, {viewer}));
            Require(data.Find("military.battle.view.can_retreat") && data.ResolveBool("military.battle.view.can_retreat") == retreat,
                domain + " retreat visibility");
            Require(Roster(battle) == state.Related(battle, "dillen.battle.attacker").size()
                + state.Related(battle, "dillen.battle.defender").size(), domain + " formation count");
            const auto parts = Side(battle, viewer, *record, "attacker", naval) + Side(battle, viewer, *record, "defender", naval);
            Require(Rows("military.battle.parts") == parts && Rows("military.battle.air_rows") == (naval ? 0 : parts)
                && !Rows("military.battle.members") && data.ResolveBool("military.battle.positioning.available") == naval,
                domain + " mixed or missing detail rows");
        }
        Publish(outsider->second);
        Require(!data.FindStableListItem("military.battles", battle.value) && !Roster(battle)
            && !data.ResolveBool("military.fight.available") && !data.ResolveBool("military.battle.view.available")
            && !data.Find("military.battle.view.id") && !Rows("military.battle.parts") && !Rows("military.battle.air_rows")
            && !data.ResolveBool("military.battle.positioning.available"), domain + " stale selection leaked to " + outsider->first);
    }
};

inline bool Check(host::StandaloneSession& session, const Countries& countriesToCheck, std::uint64_t worldId,
    const kernel::AlgorithmExecutionPolicy& policy, const kernel::AlgorithmExecutionPolicy& commandPolicy, const Save& opening)
{
    const char* stage = "opening";
    try
    {
        world::AuthoritativeWorld branch;
        runtime::KernelRuntime sandbox(branch, session.Runtime().Catalog(), runtime::WorldEventRetention::DispatchOnly);
        const Scenario state{sandbox, policy, commandPolicy};
        const Entity world{worldId};
        const auto load = [&] {
            Require(static_cast<bool>(persistence::RuntimePersistenceService{}.Load(sandbox, opening)), "load battle branch");
            state.CheckClock(world);
        };
        load();
        stage = "air engagement";
        Air air{state, world};
        air.Prepare(countriesToCheck);
        auto& watch = air.groups.at(2);
        auto& reinforcement = air.groups.at(3);
        if (watch.unit.value < reinforcement.unit.value) std::swap(watch, reinforcement);
        Require(watch.owner == reinforcement.owner && watch.unit.value > reinforcement.unit.value,
            "expected a lower-ID reinforcement on the same side");
        air.Contact();
        state.AdvanceHour();
        air.CheckSides(4);
        stage = "air panel";
        Panel(session, state).Inspect(air.battle, air.zone, "air", countriesToCheck);
        stage = "naval engagement";
        load();
        const auto sortie = state.Select(countriesToCheck, true, Scenario::Route::SurfaceSortie);
        state.NavalContact(countriesToCheck, world);
        const auto battles = state.Related(sortie.unit, Air::membership, true);
        Require(battles.size() == 1, "missing active naval engagement after fire");
        stage = "naval panel";
        Panel(session, state).Inspect(battles.front(), sortie.destination, "naval", countriesToCheck);
        std::cout << "ASSEMBLY_BATTLE_VIEW_OK air_formations=4 wings=5 naval=engaged sides=both outsider=hidden" << std::endl;
        return true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_BATTLE_VIEW_FAILED " << stage << ": " << error.what() << std::endl;
        return false;
    }
}

}
