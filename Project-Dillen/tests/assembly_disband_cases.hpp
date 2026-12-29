#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <variant>

#include "mechanism_value.hpp"

namespace dillen::tests::assembly_disband {

template<class Scenario, class Entity, class Confirm>
void Check(const Scenario& state, Entity unit, Confirm&& confirm)
{
    using Object = kernel::MechanismValue::Object;
    using List = kernel::MechanismValue::List;
    constexpr auto program = "dillen.assembly.reorg::disband";
    constexpr auto military = "dillen.force.military";
    constexpr auto officers = "dillen.country.officers";
    constexpr auto commander = "dillen.force.commander";
    const auto parts = state.Related(unit, Scenario::parent, true);
    const auto leaders = state.Related(unit, commander);
    if (parts.empty() || state.template Field<std::string>(unit, Scenario::node, "kind") != "division"
        || !state.Eligible(program, state.Arguments(unit, {state.country, state.world}))
        || state.Eligible(program, state.Arguments(parts.front(), {state.country, state.world})))
        throw std::runtime_error("disband must accept the paid division but reject a brigade");

    const auto raw = [](double amount) { return std::llround(amount * 1000.0); };
    std::int64_t strength = 0, maximum = 0, men = 0;
    for (const auto part : parts)
    {
        const auto& stats = state.template Field<Object>(part, military, "paid_attributes");
        const auto present = raw(state.template Field<double>(part, military, "strength"));
        strength += present;
        if ((!stats.count("combat_width") || std::get<double>(stats.at("combat_width").data) <= 0.0)
            && (present < 100 || raw(state.template Field<double>(part, military, "organisation")) < 1000))
            continue;
        maximum += raw(std::get<double>(stats.at("max_strength").data));
        const auto& key = state.template Field<std::string>(part, Scenario::node, "key");
        men += raw(stats.count("build_cost_manpower") ? std::get<double>(stats.at("build_cost_manpower").data)
                                                      : state.UnitValue(key.c_str(), "build_cost_manpower"));
    }
    const auto share = maximum == 0 ? -1 : strength * 1000 / maximum;
    const auto expected = std::max(0.0, state.Manpower() + static_cast<double>(share * men / 1000) / 1000.0);
    const auto pool = state.template Field<double>(state.country, officers, "pool");
    auto receipts = state.template Field<List>(state.country, Scenario::projects, "completed");
    for (std::size_t index = 0; index < receipts.size(); ++index)
    {
        auto& receipt = std::get<Object>(receipts[index].data);
        if (receipt.count("unit") && std::get<kernel::MechanismReference>(receipt.at("unit").data).value == unit.value)
            receipt.erase("unit");
    }
    confirm();

    if (state.template Field<List>(state.country, Scenario::projects, "completed") != receipts)
        throw std::runtime_error("disband must unlink the deployed unit without changing the order history");

    const auto& entities = state.session.Runtime().Query().Entities();
    if (entities.Find(unit) || !state.Related(unit, "dillen.country.force_node", true).empty()
        || !state.Related(unit, Scenario::parent, true).empty() || !state.Related(unit, Scenario::location).empty())
        throw std::runtime_error("disband left the formation or its relations in play");
    for (const auto part : parts)
        if (entities.Find(part) || !state.Related(part, "dillen.country.force_node", true).empty())
            throw std::runtime_error("disband left a brigade in play");
    for (const auto leader : leaders)
        if (!entities.Find(leader) || !state.Related(leader, commander, true).empty())
            throw std::runtime_error("disband did not free the commander");
    if (!(std::abs(state.Manpower() - expected) < 0.000001)
        || state.template Field<double>(state.country, officers, "pool") != pool)
        throw std::runtime_error("wrong disband manpower refund or officer loss");
}

}
