#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <set>
#include <stdexcept>
#include <string>
#include <variant>

#include "mechanism_ids.hpp"
#include "mechanism_value.hpp"

namespace dillen::tests::assembly_supply_distribution {

using Integer = std::int64_t;
using Object = kernel::MechanismValue::Object;
using Reference = kernel::MechanismReference;

template<class Type>
const Type& Member(const Object& object, const std::string& key)
{
    const auto* entry = object.get(key);
    const auto* value = entry ? std::get_if<Type>(&entry->data) : nullptr;
    if (!value) throw std::runtime_error("missing or mistyped supply field: " + key);
    return *value;
}

inline Integer Hundredths(const Object& object, const std::string& key)
{
    const double value = Member<double>(object, key);
    constexpr auto limit = (std::numeric_limits<Integer>::max)() / 1000;
    if (!std::isfinite(value) || value < 0 || value * 100.0 > static_cast<double>(limit))
        throw std::runtime_error("out-of-range supply quantity: " + key);
    const auto units = std::llround(value * 100.0);
    if (units > limit || static_cast<double>(units) / 100.0 != value)
        throw std::runtime_error("unrepresentable supply quantity: " + key);
    return units;
}

struct Allocation
{
    std::string good;
    Integer output;
    Integer allocated = 0;
    Integer sent = 0;
    std::size_t roundedDown = 0;

    void Province(const Object& inputs, Integer share, bool capital, const std::string& site)
    {
        const auto actual = Hundredths(inputs, "produced_" + good);
        const auto weighted = output * share;
        const auto expected = weighted / 1000;
        if (actual != expected || actual > output - allocated)
            throw std::runtime_error(site + " " + good + " hundredths expected=" + std::to_string(expected)
                + " actual=" + std::to_string(actual) + " remaining=" + std::to_string(output - allocated));
        if (weighted % 1000 >= 500) ++roundedDown;
        allocated += actual;
        if (!capital) sent += actual;
    }

    void Verify(const Object& distribution, const std::string& tag) const
    {
        if (Hundredths(distribution, good + "_output") != output
            || Hundredths(distribution, good + "_distributed") != sent
            || Hundredths(distribution, good + "_retained") != output - sent)
            throw std::runtime_error(tag + " inconsistent " + good + " distribution receipt");
    }
};

template<class Scenario>
void Check(const Scenario& state)
{
    constexpr auto world = "dillen.supply.world";
    constexpr auto national = "dillen.country.supply";
    constexpr auto local = "dillen.supply.province";
    const auto day = state.template Field<Integer>(state.world, world, "last_network_day");
    if (day < 0 || state.template Field<Integer>(state.world, world, "days") != 1
        || state.template Field<bool>(state.world, world, "warmup_active")
        || state.template Field<std::string>(state.world, world, "mode") != "network"
        || state.template Field<std::string>(state.world, world, "network_stage") != "consumed")
        throw std::runtime_error("first real supply day did not settle");

    std::size_t countries = 0, suppliesDown = 0, fuelDown = 0;
    const auto& entities = state.session.Runtime().Query().Entities();
    for (const auto country : entities.FindByType(kernel::StableEntityTypeId("dillen.country")))
    {
        if (state.template Field<Integer>(country, national, "last_distribution_day") != day) continue;
        const auto& tag = state.template Field<std::string>(country, "dillen.country.identity", "source_tag");
        const auto& receipt = state.template Field<Object>(country, national, "production_receipt");
        const auto& distribution = state.template Field<Object>(country, national, "production_distribution");
        const auto base = Member<Integer>(receipt, "country_base_ic_raw");
        if (base < 0 || Member<Integer>(receipt, "day") != day
            || state.template Field<Integer>(country, national, "last_production_day") != day
            || state.template Field<Integer>(country, national, "refinery_day") != day
            || state.template Field<std::string>(country, national, "production_status") != "distributed_credited_output"
            || !state.template Field<Object>(country, national, "distribution_work").empty())
            throw std::runtime_error(tag + " incomplete daily production receipt");

        const auto capital = state.One(country, "dillen.country.acting_capital");
        const auto home = state.template Field<Reference>(capital, local, "owner_area");
        const auto regions = [&](const char* relation) {
            const auto links = state.Related(country, relation);
            return std::set<kernel::EntityId>(links.begin(), links.end());
        };
        const auto cores = regions("dillen.country.core_on_region");
        const auto controlled = regions("dillen.country.controls_region");
        Allocation supplies{"supplies", Hundredths(receipt, "supplies")};
        Allocation fuel{"fuel", Hundredths(receipt, "fuel")};
        Integer counted = 0;
        for (const auto province : state.Related(country, "dillen.country.owns_region"))
        {
            const auto& inputs = state.template Field<Object>(province, local, "inputs");
            const auto site = tag + " province=" + std::to_string(
                state.template Field<Integer>(province, "dillen.map.geography", "source_id"));
            if (!state.template Field<bool>(province, local, "production_known")
                || state.template Field<Integer>(province, local, "production_day") != day)
                throw std::runtime_error(site + " missing daily allocation");
            Integer share = 0;
            if (cores.count(province) && controlled.count(province)
                && state.template Field<Integer>(province, "dillen.map.geography", "is_sea") == 0
                && state.template Field<Reference>(province, local, "owner_area") == home)
            {
                const auto weight = Member<Integer>(inputs, "production_ic_raw");
                if (Member<Integer>(inputs, "production_ic_day") != day || weight < 0 || weight > base - counted
                    || weight > (std::numeric_limits<Integer>::max)() / 1000)
                    throw std::runtime_error(site + " invalid current-day production IC");
                counted += weight;
                if (base > 0) share = weight * 1000 / base;
            }
            supplies.Province(inputs, share, province == capital, site);
            fuel.Province(inputs, share, province == capital, site);
        }
        if (counted != base) throw std::runtime_error(tag + " base IC does not match home industry");
        supplies.Verify(distribution, tag);
        fuel.Verify(distribution, tag);
        suppliesDown += supplies.roundedDown;
        fuelDown += fuel.roundedDown;
        ++countries;
    }
    std::cout << "ASSEMBLY_SUPPLY_DISTRIBUTION day=" << day << " countries=" << countries
              << " supplies_round_down=" << suppliesDown << " fuel_round_down=" << fuelDown << std::endl;
    if (!fuelDown) throw std::runtime_error("no real fuel allocation exercising downward storage rounding");

    std::size_t idle = 0, active = 0, retained = 0, limited = 0, fuelFirst = 0, rebounds = 0;
    std::size_t signedNeeds = 0, returnSkips = 0;
    for (const auto province : entities.FindByType(kernel::StableEntityTypeId("dillen.map.region")))
    {
        if (state.template Field<Integer>(province, "dillen.map.geography", "is_sea") != 0) continue;
        const auto site = "supply pull province=" + std::to_string(
            state.template Field<Integer>(province, "dillen.map.geography", "source_id"));
        const auto& amounts = state.template Field<Object>(province, local, "amounts");
        for (const std::string good : {"supplies", "fuel"})
            if (amounts.get(good) && Member<double>(amounts, good) < 0)
                throw std::runtime_error(site + " negative " + good + " stock");
        if (!state.template Field<bool>(province, local, "flow_processed")) continue;
        const auto signedHundredths = [&](const Object& object, const std::string& good) -> Integer {
            const auto value = Member<double>(object, good);
            constexpr auto limit = (std::numeric_limits<Integer>::max)() / 1000;
            if (!std::isfinite(value) || std::abs(value) * 100.0 > static_cast<double>(limit))
                throw std::runtime_error(site + " out-of-range signed " + good + " quantity");
            const auto amount = std::llround(value * 100.0);
            if (amount < -limit || amount > limit || static_cast<double>(amount) / 100.0 != value)
                throw std::runtime_error(site + " unrepresentable signed " + good + " quantity");
            return amount;
        };
        const auto& request = state.template Field<Object>(province, local, "request");
        const auto& demand = state.template Field<Object>(province, local, "demand");
        const auto& returned = state.template Field<Object>(province, local, "returned");
        const auto& snapshot = state.template Field<Object>(province, local, "snapshot");
        const bool capital = state.template Field<bool>(province, local, "capital_alias");
        const auto askedSupplies = signedHundredths(request, "supplies");
        const auto askedFuel = signedHundredths(request, "fuel");
        const bool wanted = askedSupplies > 0 || askedFuel > 0;
        const bool rooted = state.template Field<bool>(province, local, "root_assigned");
        const bool valid = state.template Field<bool>(province, local, "snapshot_valid");
        const auto heldSupplies = Hundredths(snapshot, "supplies");
        const auto heldFuel = Hundredths(snapshot, "fuel");
        const bool fresh = valid && !capital && wanted;
        const bool keepBoth = fresh && ((!heldSupplies && !heldFuel)
            || (askedSupplies > 0 && heldSupplies < askedSupplies && askedFuel > 0 && heldFuel < askedFuel));
        if (keepBoth) ++returnSkips;
        if (!capital && wanted) ++active;
        if (!capital && !wanted) ++idle;
        const auto units = [&](double value) -> Integer {
            constexpr auto limit = (std::numeric_limits<Integer>::max)() / 1000;
            if (!std::isfinite(value) || value < 0 || value * 100.0 > static_cast<double>(limit))
                throw std::runtime_error(site + " invalid pull quantity");
            return std::llround(value * 100.0);
        };
        const auto adjacent = [&](const auto& visit) {
            const auto root = state.template Field<Reference>(province, local, "root");
            const auto distance = state.template Field<double>(province, local, "distance");
            for (const auto* relation : {"dillen.map.borders", "dillen.map.connection"})
                for (const bool incoming : {false, true})
                    for (const auto other : state.Related(province, relation, incoming))
                    {
                        if (state.template Field<Integer>(other, "dillen.map.geography", "is_sea") != 0
                            || !state.template Field<bool>(other, local, "root_assigned")
                            || state.template Field<Reference>(other, local, "root") != root) continue;
                        visit(other, state.template Field<double>(other, local, "distance") - distance);
                    }
        };
        bool distinct = false;
        for (const std::string good : {"supplies", "fuel"})
        {
            const auto asked = good == "supplies" ? askedSupplies : askedFuel;
            const auto localNeed = signedHundredths(demand, good);
            if (asked < 0 || localNeed < 0) ++signedNeeds;
            const auto passed = Hundredths(state.template Field<Object>(province, local, "used"), good);
            const auto noted = good == "supplies" ? heldSupplies : heldFuel;
            const auto sentBack = Hundredths(returned, good);
            const auto lost = Hundredths(state.template Field<Object>(province, local, "tax_loss"), good);
            if (asked <= 0 && lost)
                throw std::runtime_error(site + " loss without a " + good + " request");
            if (fresh && sentBack && (keepBoth || sentBack > noted))
                throw std::runtime_error(site + " invalid " + good + " return from pre-return stock");
            if (valid && !capital && sentBack && !localNeed)
            {
                auto spare = noted - (asked > 0 ? asked : 0);
                if (returned.get("overseas_capacity"))
                {
                    const auto capacity = Hundredths(returned, "overseas_capacity");
                    if (spare > capacity) spare = capacity;
                }
                if (wanted && sentBack != spare)
                    throw std::runtime_error(site + " wrong pre-return " + good + " snapshot");
                if (!wanted && noted != sentBack) distinct = true;
            }
            if (!passed || !state.Related(province, "dillen.map.port_sea").empty()) continue;
            const auto forwarded = asked - (!capital && localNeed < 0 ? 2 * localNeed : 0);
            if (passed > forwarded) throw std::runtime_error(site + " unrequested land transfer of " + good);
            const auto previous = signedHundredths(state.template Field<Object>(province, local, "previous_request"), good);
            const auto used = Hundredths(state.template Field<Object>(province, local, "previous_used"), good);
            if (!rooted || !used || used >= previous) continue;
            const auto capacity = units(state.template Field<double>(province, local, "throughput"));
            Integer bound = 0, first = 0;
            adjacent([&](kernel::EntityId other, double delta) {
                if (delta <= 0 || !state.template Field<bool>(other, local, "flow_processed")
                    || state.template Field<bool>(other, local, "capital_alias")) return;
                const auto drawn = signedHundredths(state.template Field<Object>(other, local, "request"), good);
                if (drawn <= 0) return;
                const auto loss = units(state.template Field<double>(other, local, "tax"));
                const auto need = drawn + loss;
                const auto ratio = need >= previous ? 1000 : need * 1000 / previous;
                const auto offer = capacity * ratio / 1000;
                const auto capped = need < offer ? need : offer;
                const auto extra = (need < capacity ? need : capacity) - capped;
                if (extra > first) first = extra;
                if (bound < passed) bound += capped;
            });
            if (passed > bound && (good != "fuel" || passed - bound > first))
                throw std::runtime_error(site + " exceeded historical " + good + " pull limit");
            if (passed > bound) ++fuelFirst;
            ++limited;
        }
        if (distinct) ++retained;
        if (!rooted || !wanted || capital || !valid
            || !state.template Field<Integer>(province, local, "neighbor_count")) continue;
        const double share = state.template Field<double>(province, local, "share");
        if (share >= 0) continue;
        bool congested = false;
        adjacent([&](kernel::EntityId other, double delta) {
            if (delta >= 0 || !state.template Field<bool>(other, local, "throughput_known")) return;
            const auto capacity = state.template Field<double>(other, local, "throughput");
            const auto asked = signedHundredths(state.template Field<Object>(other, local, "request"), "fuel");
            if (asked >= units(capacity) + units(-share)) congested = true;
        });
        if (!congested) throw std::runtime_error(site + " negative fuel share without nearer congestion");
        ++rebounds;
    }
    if (!idle || !active) throw std::runtime_error("first day lacks idle or requesting supply provinces");
    std::cout << "ASSEMBLY_SUPPLY_PULL day=" << day << " idle=" << idle << " active=" << active
              << " idle_distinct_return=" << retained << " limit_checks=" << limited
              << " fuel_first_witnesses=" << fuelFirst << " fuel_rebounds=" << rebounds
              << " signed_needs=" << signedNeeds << " return_skip_checks=" << returnSkips << std::endl;
}

}
