#pragma once

#include <cmath>
#include <cstdint>
#include <exception>
#include <iostream>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "assembly_diplomacy_acceptance.hpp"
#include "assembly_service_movement_acceptance.hpp"
#include "authoritative_world.hpp"

namespace dillen::tests::assembly_plan_armies {

using assembly_diplomacy::Countries;
using assembly_diplomacy::Entity;
using assembly_diplomacy::Require;
using assembly_diplomacy::Save;
using assembly_diplomacy::Scenario;
using assembly_diplomacy::Value;
using Integer = std::int64_t;
using Object = Value::Object;

inline const Object& Fields(const Value& value) { return std::get<Object>(value.data); }
inline Integer Number(const Object& row, const char* key) { return std::get<Integer>(row.at(key).data); }

inline Integer Raw(const Value& value)
{
    if (const auto* integer = std::get_if<Integer>(&value.data)) return *integer * 1000;
    return std::llround(std::get<double>(value.data) * 1000.0);
}

struct Cases
{
    const Scenario& state;
    const assembly_service::Scenario& forces;
    const kernel::StaticDefinitionRegistry& definitions;
    Entity country;

    static constexpr auto node = "dillen.force.node";
    static constexpr auto military = "dillen.force.military";
    static constexpr auto parent = "dillen.force.parent";
    static constexpr auto owner = "dillen.country.force_node";
    static constexpr auto ai = "dillen.country.ai";

    std::string Key(Entity unit) const
    {
        const auto ref = state.Reference(unit);
        return std::to_string(static_cast<unsigned>(ref.kind)) + ":" + std::to_string(ref.type) + ":" + std::to_string(ref.value);
    }

    Integer Site(Entity unit) const
    {
        return forces.Field<Integer>(state.Target(unit, forces.location), forces.geography, "source_id");
    }

    Value Measure() const
    {
        const auto result = state.engine.ApplyContextProgram(kernel::StableContextProgramId("dillen.ai.armies::measure"),
            std::nullopt, state.Arguments(country, {state.world}), state.engine.Query().Tick(), state.commandPolicy);
        Require(result && result.commit, "measure status=" + std::to_string(static_cast<int>(result.status))
            + " " + result.precondition.message + " " + result.effects.message);
        const auto component = kernel::StableComponentTypeId(ai);
        const auto slot = state.engine.Catalog().ResolveComponentFieldSlot(component, 1, "plan_land");
        for (const auto& change : result.commit->changes)
        {
            const auto* write = std::get_if<kernel::ComponentFieldChange>(&change);
            Require(write && write->owner == country && write->component == component && slot && write->field == *slot,
                "measure wrote outside the selected country's plan_land");
        }
        const auto& projection = state.Field(country, ai, "plan_land");
        const auto& fields = Fields(projection);
        Require(fields.size() == 3 && fields.count("by_head") && fields.count("by_province") && fields.count("by_unit"),
            "plan_land shape");
        return projection;
    }

    void Stance(Entity head, Integer stance) const
    {
        auto arguments = state.Arguments(country, {});
        arguments.inputs["request"] = Value(Object{{"headquarters", Value(state.Reference(head))}, {"stance", Value(stance)}});
        const auto result = state.engine.ApplyContextProgram(kernel::StableContextProgramId("dillen.assembly.theatre::set_plan"),
            std::nullopt, arguments, state.engine.Query().Tick(), state.commandPolicy);
        Require(result && result.commit, "set_plan rejected: " + result.precondition.message + " " + result.effects.message);
        Require(Number(Fields(forces.Field<Object>(head, node, "values").at("plan")), "stance") == stance, "stance not set");
    }

    std::vector<Entity> Brigades(Entity unit) const
    {
        std::vector<Entity> result;
        for (const auto part : forces.Related(unit, parent, true))
            if (state.Field(part, node, "kind") == Value("regiment")) result.push_back(part);
        return result;
    }

    Integer Power(Entity unit) const
    {
        Integer total = 0;
        for (const auto part : Brigades(unit))
        {
            if (!forces.Field<Object>(part, military, "combat_values").count("service_profile"))
                state.Apply("dillen.force.initialization::service_profile", part, {});
            const auto& profile = Fields(forces.Field<Object>(part, military, "combat_values").at("service_profile"));
            const auto& values = forces.Field<Object>(part, node, "values");
            const auto* type = definitions.Resolve(std::get<kernel::MechanismReference>(values.at("type").data));
            Require(type && profile.at("definition") == values.at("type")
                && profile.at("components") == values.at("technology_components"), "stale installed model");
            const auto& stats = Fields(profile.at("stats"));
            const auto toughness = Raw(stats.at("toughness"));
            const auto extra = toughness - Raw(type->fields.at("toughness"));
            if (type->fields.at("source_key") == Value("infantry_brigade"))
                Require(extra > 0, "infantry missing its installed toughness bonus");
            const auto defence = (Raw(stats.at("defensiveness")) + toughness + extra) / 10;
            const auto attack = Raw(stats.at("soft_attack")) + Raw(stats.at("hard_attack")) + Raw(stats.at("ap_attack"));
            const auto score = (attack + defence + Raw(stats.at("armor_value"))) * (2000 - Raw(stats.at("softness"))) / 1000;
            const auto strength = Raw(state.Field(part, military, "strength")) / 100;
            const auto organisation = Raw(state.Field(part, military, "organisation")) / 100;
            total += strength * score / 1000 * organisation / 1000;
        }
        return total;
    }

    Integer LandingDefence(Entity unit) const
    {
        Integer total = 0;
        for (const auto part : Brigades(unit))
        {
            const auto& values = forces.Field<Object>(part, node, "values");
            const auto* type = definitions.Resolve(std::get<kernel::MechanismReference>(values.at("type").data));
            Require(type != nullptr, "missing brigade type in landing estimate");
            const auto& paid = forces.Field<Object>(part, military, "paid_effective_attributes");
            const auto& profile = Fields(forces.Field<Object>(part, military, "combat_values").at("service_profile"));
            const auto& stats = Fields(profile.at("stats"));
            const auto maximum = Raw(paid.count("max_strength") ? paid.at("max_strength")
                : stats.count("max_strength") ? stats.at("max_strength") : type->fields.at("max_strength"));
            Require(maximum > 0, "missing reference strength in landing estimate");
            const auto share = Raw(state.Field(part, military, "strength")) * 1000 / maximum;
            total += type->fields.at("source_key") == Value("hq_brigade") ? share / 3 : share;
        }
        return total;
    }

    void Province(const Value& measured, const char* id, Integer power, Integer brigades, Integer formations,
        Integer fighting, Integer defence) const
    {
        const auto& row = Fields(Fields(Fields(measured).at("by_province")).at(id));
        Require(row.size() == 6 && Number(row, "defence") == defence && Number(row, "power") == power
                && Number(row, "brigades") == brigades && Number(row, "formations") == formations && Number(row, "divisions") == 1
            && Number(row, "fighting_brigades") == fighting, std::string("province ") + id + " power="
                + std::to_string(Number(row, "power")) + " expected=" + std::to_string(power)
                + " fighting=" + std::to_string(Number(row, "fighting_brigades"))
                + " defence=" + std::to_string(Number(row, "defence")) + " expected=" + std::to_string(defence));
    }

    void CheckLoss(Value expected, Entity head, Integer power, Integer brigades, Integer divisions) const
    {
        auto& heads = std::get<Object>(std::get<Object>(expected.data).at("by_head").data);
        auto& row = std::get<Object>(heads.at(Key(head)).data);
        Require(row.size() == 3 && Number(row, "our_power") >= power && Number(row, "land_brigades") >= brigades
            && Number(row, "division_count") >= divisions, "head misses assigned units or uses a non-reference key");
        row["our_power"] = Value(Number(row, "our_power") - power);
        row["land_brigades"] = Value(Number(row, "land_brigades") - brigades);
        row["division_count"] = Value(Number(row, "division_count") - divisions);
        Require(Measure() == expected, "wrong command-chain delta or province facts changed, expected loss="
            + std::to_string(power) + " brigades=" + std::to_string(brigades));
    }

    void March(Entity division) const
    {
        const auto origin = state.Target(division, forces.location);
        for (const bool incoming : {false, true})
            for (const auto site : forces.Related(origin, "dillen.map.borders", incoming))
            {
                if (!state.Linked(country, forces.control, site)) continue;
                const auto arguments = state.Arguments(division, {country, site});
                if (!forces.Predicate("dillen.force.movement::move", arguments)) continue;
                forces.Apply("dillen.force.movement::move", arguments);
                Require(!forces.Field<Value::List>(division, forces.movement, "route").empty()
                    && state.Target(division, forces.location) == origin, "move did not leave an active route");
                return;
            }
        Require(false, "1627 division has no legal friendly march");
    }

    void Readiness(Entity corps, Entity division, Entity other) const
    {
        const auto otherPower = Power(other);
        const auto otherDefence = LandingDefence(other);
        Entity headquarters{}, support{};
        for (const auto part : Brigades(corps))
        {
            const auto& stats = Fields(Fields(forces.Field<Object>(part, military, "combat_values").at("service_profile")).at("stats"));
            if (Raw(stats.at("combat_width")) > 0) headquarters = part;
            else support = part;
        }
        const auto line = Brigades(division);
        Require(headquarters.value && support.value && line.size() == 3, "missing frontage and support sample");
        const auto set = [&](double strength, double organisation) {
            kernel::WorldTransaction setup;
            state.TradeField(setup, headquarters, military, "strength", Value(0.1));
            state.TradeField(setup, headquarters, military, "organisation", Value(organisation));
            state.TradeField(setup, support, military, "strength", Value(0.0));
            state.TradeField(setup, support, military, "organisation", Value(0.0));
            for (const auto part : line)
            {
                state.TradeField(setup, part, military, "strength", Value(part == line.front() ? strength : 0.0));
                state.TradeField(setup, part, military, "organisation", Value(part == line.front() ? 0.0 : 1.5));
            }
            Require(static_cast<bool>(state.engine.ApplyImmediate(setup, state.engine.Query().Tick())), "readiness fixture");
        };
        set(0.300, 1.000);
        const auto exact = Measure();
        Province(exact, "1527", otherPower + Power(corps), 5, 2, 5, otherDefence + LandingDefence(corps));
        Province(exact, "1627", 0, 3, 1, 3, LandingDefence(division));
        set(0.299, 0.999);
        const auto below = Measure();
        Province(below, "1527", otherPower + Power(corps), 5, 2, 3, otherDefence + LandingDefence(corps));
        Province(below, "1627", 0, 3, 1, 0, LandingDefence(division));
    }

    void Run(const char*& stage) const
    {
        stage = "GER I Corps";
        Entity corps{};
        for (const auto unit : forces.Related(country, owner))
            if (state.Field(unit, node, "kind") == Value("corps") && Site(unit) == 1527) corps = unit;
        Require(corps.value && Brigades(corps).size() == 2, "expected corps with HQ and artillery at 1527");
        const auto head = state.Target(corps, parent);
        Require(state.Field(head, node, "kind") == Value("theatre"), "GER theatre chain");
        std::map<Integer, Entity> divisions;
        for (const auto child : forces.Related(corps, parent, true))
            if (state.Field(child, node, "kind") == Value("division")) divisions.emplace(Site(child), child);
        Require(divisions.size() == 3, "opening corps division count");
        const auto division = divisions.at(1627);
        stage = "opening projection";
        const auto initial = Measure();
        Stance(head, 2);
        const auto defence = Measure();
        Require(Fields(initial).at("by_province") == Fields(defence).at("by_province"), "plan activation changed province facts");
        stage = "installed models";
        const auto first = Power(divisions.at(1527));
        const auto second = Power(divisions.at(1748));
        const auto third = Power(division);
        const auto staff = Power(corps);
        Require(first > 0 && second > 0 && third > 0 && staff > 0 && third * 1080 / 1000 > third, "missing actual brigade power");
        const auto base = first + second + third;
        const auto fortified = first * 1160 / 1000 + second + third * 1080 / 1000;

        stage = "province and reload";
        const auto& heads = Fields(Fields(defence).at("by_head"));
        Require(heads.size() == 1 && heads.count(Key(head)), "opening GER theatre key or foreign headquarters");
        const auto& command = Fields(heads.at(Key(head)));
        const auto assignedDivisions = Number(command, "division_count");
        const auto assignedBrigades = Number(command, "land_brigades");
        Require(assignedDivisions == 42 && assignedBrigades == 149,
            "opening GER counts expected divisions=42 land_brigades=149 actual divisions=" + std::to_string(assignedDivisions)
                + " land_brigades=" + std::to_string(assignedBrigades) + " theatre=" + Key(head));
        Province(defence, "1527", first + staff, 5, 2, 5, LandingDefence(divisions.at(1527)) + LandingDefence(corps));
        Province(defence, "1748", second, 3, 1, 3, LandingDefence(divisions.at(1748)));
        Province(defence, "1627", third, 3, 1, 3, LandingDefence(division));
        state.Reload(state.Checkpoint());
        Require(state.Field(country, ai, "plan_land") == defence && Measure() == defence, "reload or repeated measurement");

        stage = "invasion reservation";
        const auto initialInvasion = state.Field(country, ai, "invasion");
        const auto setInvasion = [&](Value orders) {
            kernel::WorldTransaction setup;
            state.TradeField(setup, country, ai, "invasion", std::move(orders));
            Require(static_cast<bool>(state.engine.ApplyImmediate(setup, state.engine.Query().Tick())), "invasion reservation fixture");
        };
        setInvasion(Value(Object{{"taken", Value(Object{{Key(division), Value(true)}})}}));
        CheckLoss(defence, head, third * 1080 / 1000, 3, 1);
        setInvasion(initialInvasion);
        Require(Measure() == defence, "released landing formation was not returned to its theatre");

        stage = "moving";
        March(division);
        CheckLoss(defence, head, third * 1080 / 1000 - third, 0, 0);
        state.Apply("dillen.force.movement::halt", division, {country});
        Require(Measure() == defence, "halt did not restore fort bonus");

        stage = "defensive detachment";
        state.Apply("dillen.force.commands::detach", corps, {country, head});
        CheckLoss(defence, head, fortified, 11, 3);
        state.Apply("dillen.force.commands::attach", corps, {country, head});
        Require(Measure() == defence, "reattachment did not restore subordinates");

        stage = "attacking detachment";
        Stance(head, 3);
        const auto attack = Measure();
        Require(Fields(attack).at("by_province") == Fields(defence).at("by_province"), "stance changed provincial power");
        state.Apply("dillen.force.commands::detach", corps, {country, head});
        CheckLoss(attack, head, base, 11, 3);
        stage = "frontage";
        Readiness(corps, division, divisions.at(1527));
        std::cout << "ASSEMBLY_PLAN_ARMIES GER divisions=3 brigades=11 base=" << base << " fortified=" << fortified
                  << " defence=ok reservation=ok march=ok detach=ok frontage=ok reload=ok" << std::endl;
    }
};

inline bool Check(host::StandaloneSession& session, const Countries& countries, std::uint64_t worldId,
    const kernel::AlgorithmExecutionPolicy& policy, const kernel::AlgorithmExecutionPolicy& commandPolicy, const Save& opening)
{
    const char* stage = "opening";
    try
    {
        world::AuthoritativeWorld branch;
        runtime::KernelRuntime sandbox(branch, session.Runtime().Catalog(), runtime::WorldEventRetention::DispatchOnly);
        const Scenario state{sandbox, policy, countries, Entity{worldId}, commandPolicy};
        const assembly_service::Scenario forces{sandbox, policy, commandPolicy};
        state.Reload(opening);
        Cases{state, forces, session.StaticDefinitions(), countries.at("GER")}.Run(stage);
        return true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_PLAN_ARMIES_FAILED " << stage << " " << error.what() << std::endl;
        return false;
    }
}

}
