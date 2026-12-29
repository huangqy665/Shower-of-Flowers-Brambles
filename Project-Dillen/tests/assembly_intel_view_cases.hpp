#pragma once

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>
#include "algorithm_execution_budget.hpp"
#include "query_evaluator.hpp"
#include "standalone_session.hpp"
#include "assembly_province_intel_cases.hpp"

namespace dillen::tests::assembly_intel_view {

using assembly_diplomacy::Countries;
using assembly_diplomacy::Entity;
using assembly_diplomacy::Require;
using assembly_diplomacy::Save;
using assembly_diplomacy::Scenario;
using assembly_diplomacy::Value;
using Fixture = assembly_province_intel::Fixture;
using Intel = assembly_province_intel::Cases;
using Integer = std::int64_t;
using List = Value::List;
using Object = Value::Object;
using Reference = kernel::MechanismReference;
using Setup = kernel::WorldTransaction;

struct Counters
{
    List own;
    List contacts;
    List leaders;
    List figures;
};

struct Division
{
    Entity unit;
    Entity owner;
    Object marker;
    Object leaders;
    Object figures;
};

struct Cases
{
    const host::StandaloneSession& session;
    const Scenario& state;
    const Intel intel{state};
    const Fixture& fixture = intel.fixture;
    const Entity site = Fixture::Province(9121);
    const Entity observer = state.countries.at("CHI");
    static constexpr auto reports = "dillen.force.intelligence";
    static constexpr auto pools = "dillen.country.political_pools";
    static constexpr auto clockType = "dillen.world.clock";

    List Read(const std::string& name, Entity subject, const Object& inputs = {},
        std::optional<Entity> viewer = {}) const
    {
        for (const auto& asset : session.PresentationAssets())
            for (const auto& query : asset.queries)
                if (query.name == name)
                {
                    kernel::CompiledQueryBinding binding;
                    std::string detail;
                    if (!kernel::CompileQueryBinding(query.binding, state.engine.Catalog(), binding, detail))
                        throw std::runtime_error(name + ": " + detail);
                    std::vector<std::optional<std::vector<Reference>>> roles;
                    if (viewer) roles.push_back(std::vector<Reference>{state.Reference(*viewer)});
                    runtime::AlgorithmExecutionBudget budget(state.policy);
                    const auto result = runtime::EvaluateQueryBinding(binding, state.engine.Query(),
                        state.engine.Catalog(), {kernel::QuerySubjectKind::Entity, subject.value}, budget, roles, &inputs);
                    Require(result || (result.status == runtime::QueryEvaluationStatus::Empty && result.items.empty()),
                        name + " line " + std::to_string(result.span.begin.line) + " status="
                        + std::to_string(static_cast<int>(result.status)) + " " + result.message);
                    List rows;
                    for (const auto& item : result.items) rows.push_back(item.value);
                    return rows;
                }
        throw std::runtime_error("missing query " + name);
    }

    Value One(const std::string& name, Entity subject, const Object& inputs = {},
        std::optional<Entity> viewer = {}) const
    {
        const auto rows = Read(name, subject, inputs, viewer);
        Require(rows.size() == 1, name + " expected one value, got " + std::to_string(rows.size()));
        return rows.front();
    }

    const Value& Rule(kernel::StaticDefinitionId id, const char* field) const
    {
        const auto& catalog = state.engine.Catalog();
        const auto slot = catalog.ResolveStaticDefinitionFieldSlot(id, field);
        const auto* value = slot ? catalog.FindStaticDefinitionValue(id, *slot) : nullptr;
        Require(value != nullptr, std::string("missing rule ") + field);
        return *value;
    }

    void Province(const char* tag, int level, const char* visibleGroup) const
    {
        const auto viewer = state.countries.at(tag);
        intel.Level(site, tag, level);
        const auto reading = One("province.intel", site, {}, viewer);
        const auto* actual = std::get_if<Integer>(&reading.data);
        Require(actual && *actual == level, std::string("province.intel ") + tag + " expected "
            + std::to_string(level) + " got " + (actual ? std::to_string(*actual) : "non-integer"));
        const auto vision = One("map.vision", viewer);
        const auto& groups = std::get<Object>(vision.data);
        const auto target = Value(state.Reference(site));
        bool seen = false;
        for (const auto& [key, cells] : groups)
        {
            const auto& regions = std::get<List>(cells.data);
            if (std::find(regions.begin(), regions.end(), target) == regions.end()) continue;
            Require(level >= 2, std::string("map.vision leaked Dallas via ") + key + " to " + tag);
            if (visibleGroup && key == visibleGroup) seen = true;
        }
        Require(seen == (level >= 2), std::string("map.vision missing ") + (visibleGroup ? visibleGroup : "visibility"));

        const Object inputs{{"intel", reading}};
        const auto& buildings = fixture.Fields(site, Fixture::buildings, "levels");
        Require(buildings.count("infra") && buildings.count("industry"), "Dallas lacks infra or industry");
        Object expected;
        if (level >= 6) expected = buildings;
        else if (level >= 1) expected["infra"] = buildings.at("infra");
        Require(One("province.levels", site, inputs) == Value(expected), "province.levels wrong building disclosure");

        const auto& base = fixture.Fields(site, "dillen.map.base_values", "amounts");
        for (const std::string key : {"energy", "metal", "rare_materials", "crude_oil", "manpower", "leadership"})
        {
            Require(base.count(key) && std::get<double>(base.at(key).data) > 0.0, "missing positive Dallas " + key);
            const auto name = "province." + key;
            const auto rows = Read(name, site, inputs);
            Require(level < 9 ? rows.empty() : rows.size() == 1 && rows.front() == base.at(key),
                name + (level < 9 ? " leaked below 9" : " did not match province base"));
        }
        Require(Read("province.network", site, {}, viewer).empty(), "unexpected underground network disclosure");
        const auto risk = Read("province.revolt_risk", site, inputs);
        const auto suppression = Read("province.suppression", site, inputs, viewer);
        if (level < 9)
        {
            Require(risk.empty() && suppression.empty(), "province security data leaked below 9");
            return;
        }
        const auto& work = fixture.Fields(site, "dillen.supply.province", "source_work");
        Require(work.count("revolt_risk") ? risk.size() == 1 && risk.front() == work.at("revolt_risk") : risk.empty(),
            "province.revolt_risk differs from source_work");
        const auto& record = fixture.Fields(site, Fixture::network, "suppression");
        const auto rules = kernel::StableStaticDefinitionId(kernel::StableStaticDefinitionTypeId("dillen.underground.rules"),
            "dillen.underground.native");
        const auto chance = std::get<double>(Rule(rules, "detection_chance").data);
        Require(suppression.size() == 1 && suppression.front() == Value(chance * std::get<double>(record.at("value").data)),
            "province.suppression differs from the garrison calculation");
    }

    Object Find(const std::string& name, const List& rows, Entity unit) const
    {
        const auto id = Value(state.Reference(unit));
        Object found;
        for (const auto& item : rows)
        {
            const auto& row = std::get<Object>(item.data);
            Require(row.count("id") != 0, name + " missing row id");
            if (row.at("id") != id) continue;
            Require(found.empty(), name + " duplicate division");
            found = row;
        }
        return found;
    }

    Counters Project(Entity viewer) const
    {
        const auto own = Read("military.counters", viewer, {{"selecting_many", Value(false)}});
        const auto contacts = Read("military.contacts", viewer);
        const Object inputs{{"own", Value(own)}, {"contacts", Value(contacts)}};
        return {own, contacts, Read("military.counter_leaders", viewer, inputs),
            Read("military.counter_figures", viewer, inputs)};
    }

    Entity Garrison() const
    {
        const auto country = state.countries.at("USA");
        for (const auto unit : fixture.Links(site, Fixture::location, true))
            if (state.Linked(country, Fixture::forces, unit)
                && state.Field(unit, "dillen.force.node", "kind") == Value("division"))
                return unit;
        throw std::runtime_error("missing historical US division in Dallas");
    }

    Division Owner(Entity unit, const char* tag) const
    {
        const auto country = state.countries.at(tag);
        const auto rows = Project(country);
        const auto& values = fixture.Fields(unit, "dillen.force.node", "values");
        const auto marker = Find("military.counters", rows.own, unit);
        const auto leaders = Find("military.counter_leaders", rows.leaders, unit);
        const auto figures = Find("military.counter_figures", rows.figures, unit);
        Require(!marker.empty() && Find("military.contacts", rows.contacts, unit).empty(),
            std::string(tag) + " division missing or reported as foreign");
        Require(marker.at("source_id") == state.Field(site, Intel::geography, "source_id")
            && marker.at("unit_type") != Value("unknown") && marker.at("unit_type") != Value(""),
            std::string(tag) + " missing owner emblem or wrong deployment");
        Require(!leaders.empty() && values.count("name") && values.at("name") != Value("")
            && leaders.at("name") == values.at("name") && leaders.count("leader_name"),
            std::string(tag) + " military.counter_leaders missing division name");
        Require(figures.count("attack") && figures.count("defence"),
            std::string(tag) + " military.counter_figures missing owner attack/defence");
        return {unit, country, marker, leaders, figures};
    }

    void Contact(const Counters& rows, const Division& division, int level) const
    {
        const auto& tag = state.Field(division.owner, "dillen.country.identity", "source_tag");
        const auto label = std::get<std::string>(tag.data) + " level " + std::to_string(level) + ": ";
        Require(Find("military.counters", rows.own, division.unit).empty(), label + "foreign unit in military.counters");
        const auto row = Find("military.contacts", rows.contacts, division.unit);
        Require(row.empty() == (level < 2), label + "military.contacts visibility");
        if (level >= 2)
        {
            Require(row.size() == 6 && row.at("tag") == tag
                && row.at("colour") == state.Field(division.owner, "dillen.country.identity", "colour")
                && row.at("source_id") == division.marker.at("source_id") && row.at("intel") == Value(Integer{level}),
                label + "military.contacts wrong identity, intel or extra fields");
            Require(row.at("unit_type") == (level < 3 ? Value("unknown") : division.marker.at("unit_type")),
                label + "military.contacts emblem threshold");
        }
        const auto leaders = Find("military.counter_leaders", rows.leaders, division.unit);
        const auto figures = Find("military.counter_figures", rows.figures, division.unit);
        Require(level < 5 ? leaders.empty() : leaders == division.leaders,
            label + "military.counter_leaders disclosure threshold 5");
        Require(level < 7 ? figures.empty() : figures == division.figures,
            label + "military.counter_figures disclosure threshold 7");
    }

    Integer ClockUnits(const char* field) const
    {
        const auto calendar = std::get<Reference>(state.Field(state.world, clockType, "calendar").data);
        const auto units = std::get<Integer>(Rule(kernel::StaticDefinitionId{calendar.value}, field).data);
        Require(units > 0, std::string("invalid calendar ") + field);
        return units;
    }

    Integer StealPlans(Entity division) const
    {
        auto placement = fixture.Fields(observer, pools, "spy_placement");
        placement.try_emplace("foreign_by_tag", Object{});
        auto& abroad = std::get<Object>(placement.at("foreign_by_tag").data);
        abroad.try_emplace("USA", Object{});
        std::get<Object>(abroad.at("USA").data)["covert_ops_milli"] = Value(Integer{10000});
        Setup funding;
        state.TradeField(funding, observer, pools, "spy_placement", Value(std::move(placement)));
        fixture.Commit(funding, "fund CHI covert operation");
        state.Apply("dillen.covert::steal_battle_plans", site, {observer});
        const auto& spent = fixture.Fields(observer, pools, "spy_placement");
        const auto& targets = std::get<Object>(spent.at("foreign_by_tag").data);
        Require(std::get<Object>(targets.at("USA").data).at("covert_ops_milli") == Value(Integer{0}),
            "battle plans were not charged");
        const auto& observations = fixture.Fields(division, reports, "observations");
        Require(observations.count("CHI") != 0, "battle plans missed the ENG division in Dallas");
        const auto& report = std::get<Object>(observations.at("CHI").data);
        const auto expires = std::get<Integer>(report.at("expires_day").data);
        const auto origin = std::get<Integer>(state.Field(state.world, clockType, "origin_units").data);
        Require(report.at("observer") == Value(state.Reference(observer)) && report.at("level") == Value(Integer{8})
            && expires == origin / ClockUnits("units_per_day") + 15, "invalid battle plan observation");
        return expires;
    }

    void SetReportInput(int level) const
    {
        Setup setup;
        for (const auto unit : fixture.Links(site, Fixture::location, true))
        {
            auto observations = fixture.Fields(unit, reports, "observations");
            Require(observations.count("CHI") != 0, "covert operation missed a unit in Dallas");
            auto& report = std::get<Object>(observations.at("CHI").data);
            Require(report.at("observer") == Value(state.Reference(observer)), "wrong observer in covert report");
            report.at("level") = Value(Integer{level});
            state.TradeField(setup, unit, reports, "observations", Value(std::move(observations)));
        }
        Require(!setup.commands.empty(), "no actual reports for threshold check");
        fixture.Commit(setup, "vary CHI report strength");
    }

    void Alliance(bool add) const
    {
        Setup setup;
        intel.Treaty(setup, "CHI", add);
        fixture.Commit(setup, add ? "CHI-USA alliance" : "withdraw CHI-USA alliance");
        state.Pair(observer, state.countries.at("USA"), Intel::alliance, add, add);
    }

    void AtExpiry(Integer expires, bool before) const
    {
        const auto origin = std::get<Integer>(state.Field(state.world, clockType, "origin_units").data);
        const auto start = std::get<Integer>(state.Field(state.world, clockType, "origin_tick").data);
        const auto elapsed = expires * ClockUnits("units_per_day") - origin;
        const auto step = ClockUnits("units_per_tick");
        Require(start >= 0 && elapsed >= step && elapsed % step == 0, "unaligned expiry boundary");
        const auto tick = static_cast<std::uint64_t>(start + elapsed / step - (before ? 1 : 0));
        Require(state.engine.ApplyImmediate(Setup{}, tick) && state.engine.Query().Tick() == tick,
            "could not advance the isolated clock to the report boundary");
    }

    void Run(const Save& opening, std::string& stage) const
    {
        fixture.Load(opening);
        Require(state.Linked(state.countries.at("USA"), Fixture::control, site)
            && state.Linked(observer, Intel::alliance, state.countries.at("CDB"))
            && state.Field(site, Intel::geography, "has_position") == Value(true), "1936 Dallas/CHI-CDB fixture");
        state.Pair(observer, state.countries.at("USA"), Intel::alliance, false, false);
        Require(state.Field(state.world, clockType, "origin_tick") == Value(static_cast<Integer>(state.engine.Query().Tick())),
            "expected the opening tick");
        const auto division = intel.Formation("division", "regiment");
        const auto garrison = Garrison();
        for (const auto formation : {division, garrison})
            for (const auto part : fixture.Links(formation, "dillen.force.parent", true))
                if (!fixture.Fields(part, Fixture::military, "combat_values").count("service_profile"))
                    state.Apply("dillen.force.initialization::service_profile", part, {});
        const auto home = state.Target(division, Fixture::location);
        Require(home != site, "division already in Dallas");
        Setup deploy, undo;
        intel.Deploy(deploy, undo, division, site);
        fixture.Commit(deploy, "station ENG division in Dallas");
        stage = "Dallas suppression";
        state.Apply("dillen.occupation.runtime::recompute_suppression", site, {});
        stage = "owner counters";
        const auto british = Owner(division, "ENG");
        const auto american = Owner(garrison, "USA");
        const auto check = [&](int level, const char* group) {
            Province("CHI", level, group);
            const auto rows = Project(observer);
            Contact(rows, british, level);
            Contact(rows, american, level);
        };
        stage = "no sight (0)";
        check(0, nullptr);
        stage = "controller";
        Province("USA", 9, "controlled");
        stage = "faction unit without province sight";
        Province("FRA", 0, nullptr);
        const auto french = Project(state.countries.at("FRA"));
        Contact(french, british, 9);
        Contact(french, american, 0);
        stage = "steal battle plans (8)";
        const auto expires = StealPlans(division);
        check(8, "observations");
        stage = "observer isolation";
        Province("CDB", 0, nullptr);
        const auto partner = Project(state.countries.at("CDB"));
        Contact(partner, british, 0);
        Contact(partner, american, 0);
        const auto granted = fixture.Checkpoint();
        for (int level = 1; level < 8; ++level)
        {
            stage = "report input " + std::to_string(level);
            SetReportInput(level);
            check(level, level >= 2 ? "observations" : nullptr);
        }
        stage = "controller alliance (9)";
        fixture.Load(granted);
        Alliance(true);
        check(9, "alliance");
        stage = "withdraw alliance (8)";
        Alliance(false);
        check(8, "observations");
        stage = "last valid tick";
        AtExpiry(expires, true);
        check(8, "observations");
        stage = "expired but not swept (0)";
        AtExpiry(expires, false);
        Require(fixture.Fields(division, reports, "observations").count("CHI") != 0,
            "report removed before checking the expiry filter");
        check(0, nullptr);
        stage = "rollback";
        fixture.Load(opening);
        Require(state.Target(division, Fixture::location) == home
            && fixture.Fields(division, reports, "observations").empty(), "fixture did not restore opening OOB");
        intel.Level(site, "CHI", 0);
    }
};

inline bool Check(host::StandaloneSession& session, const Countries& countriesToCheck, std::uint64_t worldId,
    const kernel::AlgorithmExecutionPolicy& policy, const kernel::AlgorithmExecutionPolicy& commandPolicy, const Save& opening)
{
    std::string stage = "opening";
    try
    {
        world::AuthoritativeWorld branch;
        runtime::KernelRuntime sandbox(branch, session.Runtime().Catalog(), runtime::WorldEventRetention::DispatchOnly);
        const Scenario state{sandbox, policy, countriesToCheck, Entity{worldId}, commandPolicy};
        const Cases cases{session, state};
        cases.Run(opening, stage);
        std::cout << "ASSEMBLY_INTEL_VIEW province=0..9 vision=2 contact=2 emblem=3 leaders=5 buildings=6 "
            "figures=7 covert=8 full=9 withdrawal=ok expiry=ok" << std::endl;
        return true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_INTEL_VIEW_FAILED " << stage << ": " << error.what() << std::endl;
        return false;
    }
}

}
