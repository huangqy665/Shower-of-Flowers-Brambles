#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>
#include "assembly_service_movement_acceptance.hpp"
#include "authoritative_world.hpp"
#include "file_catalog.hpp"
#include "runtime_persistence.hpp"

namespace dillen::tests::assembly_air_supply {

using assembly_service::Entity;
using assembly_service::Integer;
using assembly_service::Require;
using assembly_service::Scenario;
using assembly_service::Value;
using Object = Value::Object;
using List = Value::List;
using Reference = kernel::MechanismReference;
using Countries = std::map<std::string, Entity>;
using Save = std::vector<std::uint8_t>;
using Cargo = std::array<Integer, 2>;

inline constexpr std::array<const char*, 2> goods{"supplies", "fuel"};
inline constexpr auto flight = "dillen.force.air_supply";
inline constexpr auto start = "dillen.force.air_supply::start";
inline constexpr auto network = "dillen.supply.world";
inline constexpr auto province = "dillen.supply.province";
inline constexpr auto stocks = "dillen.country.stockpiles";
inline constexpr auto node = "dillen.force.node";
inline constexpr auto clockType = "dillen.world.clock";

template<class Type>
inline const Type& Read(const Object& row, const char* key)
{
    const auto* entry = row.get(key);
    const auto* value = entry ? std::get_if<Type>(&entry->data) : nullptr;
    Require(value != nullptr, std::string("missing or mistyped ") + key);
    return *value;
}

inline double Number(const Value& value)
{
    if (const auto* integer = std::get_if<Integer>(&value.data)) return static_cast<double>(*integer);
    return std::get<double>(value.data);
}

inline Integer Cents(double amount)
{
    Require(std::isfinite(amount) && amount >= 0.0, "invalid air supply amount");
    return std::llround(amount * 100.0);
}

inline Cargo Amounts(const Object& fields)
{
    return {Cents(Read<double>(fields, "supplies")), Cents(Read<double>(fields, "fuel"))};
}

struct Sortie
{
    Entity actor{};
    Entity unit{};
    Entity home{};
    Entity target{};
    std::vector<Entity> wings;
    double range{};
    double speed{};
    Integer cap{};
    Cargo requested{};
    Cargo carried{};
    Cargo afterDebit{};
    Cargo afterRequest{};
    Cargo beforeDelivery{};
    Cargo afterDelivery{};
};

struct Cases
{
    const Scenario& state;
    const kernel::StaticDefinitionRegistry& definitions;
    Entity world;

    Integer Now() const
    {
        return state.Field<Integer>(world, clockType, "origin_units")
            + static_cast<Integer>(state.engine.Query().Tick()) - state.Field<Integer>(world, clockType, "origin_tick");
    }

    Save Snapshot() const
    {
        Save bytes;
        Require(static_cast<bool>(persistence::RuntimePersistenceService{}.Save(state.engine, bytes)), "save branch");
        return bytes;
    }

    void Load(const Save& bytes) const
    {
        Require(static_cast<bool>(persistence::RuntimePersistenceService{}.Load(state.engine, bytes)), "load branch");
    }

    void AuthorizeDay() const
    {
        state.CheckClock(world);
        constexpr Integer openingDay = (1941 - 1) * 365 + 334 + 6;
        Require(state.Field<Integer>(world, clockType, "origin_units") == openingDay * 24,
            "requires 1941.12.7 Day of Infamy opening");
        const auto day = Now() / 24;
        const auto last = state.Field<Integer>(world, network, "last_network_day");
        const auto days = state.Field<Integer>(world, network, "days");
        Require(state.Field<std::string>(world, network, "mode") == "network"
            && !state.Field<bool>(world, network, "warmup_active")
            && (day == openingDay || day == openingDay + 1), "expected first-day supply network");
        if (last < day)
        {
            Require(days == 0, "refusing to repeat a settled supply day");
            const auto& catalog = state.engine.Catalog();
            const auto* definition = catalog.FindDefinition(kernel::StableMechanismDefinitionId(
                kernel::StableMechanismTypeId("dillen.world.daily"), "dillen.world.daily.default"));
            Require(definition && definition->algorithm == kernel::StableAlgorithmId("dillen.world.daily_update"),
                "daily algorithm binding");
            const auto* algorithm = catalog.FindAlgorithm(definition->algorithm, definition->algorithmVersion);
            Require(algorithm != nullptr, "daily execution policy");
            const Scenario daily{state.engine, state.policy, algorithm->executionPolicy};
            daily.Apply("dillen.supply.network::daily", state.Arguments(world, {}));
        }
        Require(state.Field<Integer>(world, network, "last_network_day") == day
            && state.Field<Integer>(world, network, "days") == 1
            && state.Field<std::string>(world, network, "network_stage") == "consumed"
            && !state.Field<bool>(world, network, "warmup_active"), "daily network not consumed for current day");
        std::cout << "ASSEMBLY_AIR_SUPPLY_NETWORK day=" << day
                  << " source=" << (last == day ? "opening" : "dillen.supply.network::daily") << std::endl;
    }

    Integer Site(Entity site) const
    {
        return state.Field<Integer>(site, Scenario::geography, "source_id");
    }

    Cargo Local(Entity site, const char* field) const
    {
        return Amounts(state.Field<Object>(site, province, field));
    }

    Cargo Pool(Entity site) const
    {
        Require(state.Field<bool>(site, province, "alias_initialized") && state.Field<bool>(site, province, "pool_known"),
            "unknown pool at " + std::to_string(Site(site)));
        if (!state.Field<bool>(site, province, "capital_alias")) return Local(site, "amounts");
        const auto account = state.Field<Reference>(site, province, "pool_country");
        return Amounts(state.Field<Object>(Entity{account.value}, stocks, "amounts"));
    }

    double WingCapacity(Entity wing) const
    {
        const auto& values = state.Field<Object>(wing, node, "values");
        const auto* type = definitions.Resolve(Read<Reference>(values, "type"));
        Require(type && type->fields.at("source_key") == Value("transport_plane"), "expected transport plane");
        auto capacity = Number(type->fields.at("transport_capability"));
        const auto& components = Read<Object>(values, "technology_components");
        for (const auto& entry : components)
        {
            const auto level = std::get<Integer>(entry.second.data);
            Require(level >= 0, "negative installed component level");
            if (!level) continue;
            const auto* technology = definitions.Find(kernel::StableStaticDefinitionTypeId("dillen.technology.definition"),
                "dillen.technology." + entry.first);
            Require(technology != nullptr, "unresolved installed technology " + entry.first);
            const auto effect = technology->fields.find("transport_plane");
            if (effect == technology->fields.end()) continue;
            for (const auto& record : std::get<List>(effect->second.data))
                if (const auto* bonus = std::get<Object>(record.data).get("transport_capability"))
                    capacity += static_cast<double>(level) * Number(*bonus);
        }
        if (state.Field<bool>(wing, Scenario::transport, "capacity_ready"))
            Require(Cents(state.Field<double>(wing, Scenario::transport, "effective_capacity")) == Cents(capacity),
                "wing capacity differs from installed model");
        Require(capacity > 0.0, "nonpositive transport capacity");
        return capacity;
    }

    void CheckCapacity(Sortie& order) const
    {
        double capacity = 0.0;
        for (const auto wing : order.wings) capacity += WingCapacity(wing);
        if (!state.Field<bool>(order.unit, Scenario::transport, "capacity_ready"))
        {
            std::cout << "ASSEMBLY_AIR_SUPPLY_FIXTURE unit=" << order.unit.value
                      << " missing=formation_capacity source=installed_wings sum=" << capacity << std::endl;
            const auto component = kernel::StableComponentTypeId(Scenario::transport);
            const auto ready = state.engine.Catalog().ResolveComponentFieldSlot(component, 1, "capacity_ready");
            const auto amount = state.engine.Catalog().ResolveComponentFieldSlot(component, 1, "effective_capacity");
            Require(ready && amount, "missing transport capacity schema");
            kernel::WorldTransaction setup;
            setup.commands.push_back(kernel::WorldCommand::SetComponentField(order.unit, component, *amount, Value(capacity)));
            setup.commands.push_back(kernel::WorldCommand::SetComponentField(order.unit, component, *ready, Value(true)));
            Require(static_cast<bool>(state.engine.ApplyImmediate(setup, state.engine.Query().Tick())), "capacity fixture");
        }
        Require(state.Field<bool>(order.unit, Scenario::transport, "capacity_ready")
            && Cents(state.Field<double>(order.unit, Scenario::transport, "effective_capacity")) == Cents(capacity),
            "formation capacity is not the sum of its wings");
        const auto* rules = definitions.Find(kernel::StableStaticDefinitionTypeId("dillen.sea_air.rules"),
            "dillen.sea_air.native");
        Require(rules != nullptr, "air supply rules");
        order.cap = Cents(capacity * Number(rules->fields.at("air_supply_factor")));
        Require(order.cap > 0, "zero air supply cap");
    }

    Sortie Formation(Entity owner, const std::string& tag, Integer station, const std::set<Integer>& lines) const
    {
        Sortie order;
        order.actor = owner;
        std::set<Integer> found;
        for (const auto wing : state.Related(owner, "dillen.country.force_node"))
        {
            if (state.Field<std::string>(wing, node, "kind") != "wing") continue;
            const auto& values = state.Field<Object>(wing, node, "values");
            if (!values.get("type")) continue;
            const auto* key = state.DefinitionField(Read<Reference>(values, "type"), "source_key");
            if (!key || !(*key == Value("transport_plane"))) continue;
            const auto& history = state.Field<Object>(wing, "dillen.source.initialization", "history");
            const auto& origin = Read<Object>(Read<Object>(history, "fields"), "type");
            const auto line = Read<Integer>(origin, "line");
            if (!lines.count(line)) continue;
            const auto path = parser::FileCatalog::NormalizeVirtualPath(Read<std::string>(history, "path"));
            const auto expected = parser::FileCatalog::NormalizeVirtualPath("units/" + tag + "_DayOfInfamy.txt");
            Require(path == expected && origin.at("status") == Value("applied") && found.insert(line).second,
                "unexpected transport OOB source " + path + ":" + std::to_string(line));
            const auto parents = state.Related(wing, "dillen.force.parent");
            Require(parents.size() == 1 && (!order.unit.value || parents.front() == order.unit), "transport parent mismatch");
            order.unit = parents.front();
        }
        Require(found == lines && order.unit.value, tag + " missing DayOfInfamy transport wings");
        order.wings = state.Related(order.unit, "dillen.force.parent", true);
        const auto bases = state.Related(order.unit, Scenario::base);
        Require(order.wings.size() == lines.size() && bases.size() == 1 && Site(bases.front()) == station
            && state.Related(order.unit, Scenario::location) == bases, tag + " unexpected opening air group or station");
        order.home = bases.front();
        Require(state.Field<bool>(order.home, province, "capital_alias") == (tag == "GER"), tag + " origin alias");
        if (tag == "GER")
            Require(state.Field<Reference>(order.home, province, "pool_country") == state.Reference(owner), "Berlin treasury");
        assembly_service::Deployment movement{owner, order.unit};
        assembly_service::SelectionTrace trace;
        Require(state.ReadParts(movement, false, trace), tag + " missing transport speed or military input");
        order.speed = movement.speed;
        for (const auto wing : order.wings)
        {
            const auto radius = Read<double>(state.Field<Object>(wing, Scenario::transport, "actual"), "range");
            Require(radius > 0.0, "nonpositive wing range");
            if (!order.range || radius < order.range) order.range = radius;
        }
        CheckCapacity(order);
        state.Predicate("dillen.force.movement::air_ready", state.Arguments(order.unit, {owner}), true);
        state.Predicate("dillen.force.movement::air_station", state.Arguments(order.home, {owner}), true);
        return order;
    }

    void SelectTarget(Sortie& order) const
    {
        const auto stock = Pool(order.home);
        const auto drawn = Local(order.home, "request");
        std::vector<std::pair<double, Entity>> candidates;
        for (const auto site : state.Related(order.actor, Scenario::control))
        {
            if (site == order.home || state.Field<Integer>(site, Scenario::geography, "is_sea") != 0
                || !state.Field<bool>(site, Scenario::geography, "has_position")
                || !state.Field<bool>(site, province, "prepared") || !state.Field<bool>(site, province, "flow_processed")
                || !state.Field<bool>(site, province, "pool_known") || state.Field<bool>(site, province, "capital_alias"))
                continue;
            const auto distance = state.Distance(order.home, site);
            if (distance > order.speed + 0.01 && std::floor(distance * 4.0) <= order.range)
                candidates.emplace_back(distance, site);
        }
        std::sort(candidates.begin(), candidates.end());
        for (const auto& candidate : candidates)
        {
            const auto target = candidate.second;
            const auto request = Local(target, "request");
            const auto used = Local(target, "used");
            const auto balance = Pool(target);
            for (std::size_t index = 0; index < goods.size(); ++index)
            {
                order.requested[index] = std::clamp<Integer>(request[index] - used[index], 0, order.cap);
                order.carried[index] = std::min(stock[index], order.requested[index]);
                order.afterDebit[index] = stock[index] - order.carried[index];
                order.afterRequest[index] = drawn[index] + order.requested[index];
                order.afterDelivery[index] = balance[index] + order.carried[index];
            }
            if (order.carried == Cargo{} || !state.Predicate(start, state.Arguments(order.unit, {order.actor, target, world})))
                continue;
            order.beforeDelivery = balance;
            order.target = target;
            return;
        }
        throw std::runtime_error("no authorized multi-hour destination with real shortfall from "
            + std::to_string(Site(order.home)) + " candidates=" + std::to_string(candidates.size())
            + " stock_cents=" + std::to_string(stock[0]) + "/" + std::to_string(stock[1])
            + " speed=" + std::to_string(order.speed) + " range=" + std::to_string(order.range));
    }

    void Verify(const Sortie& order, const std::string& phase) const
    {
        const auto unit = order.unit;
        const auto& actual = state.Field<std::string>(unit, flight, "phase");
        const auto& reason = state.Field<std::string>(unit, flight, "reason");
        Require(actual == phase, "expected " + phase + ", got " + actual + " reason=" + reason);
        Require(state.Field<bool>(unit, flight, "active") == (phase != "completed")
            && state.Field<Reference>(unit, flight, "issuer") == state.Reference(order.actor)
            && state.Field<Reference>(unit, flight, "origin") == state.Reference(order.home)
            && state.Field<Reference>(unit, flight, "destination") == state.Reference(order.target),
            phase + " mission identity");
        Require(state.Related(unit, Scenario::base) == std::vector<Entity>{order.home}
            && state.Related(unit, "dillen.force.parent", true) == order.wings, phase + " base or wings changed");
        Require(Amounts(state.Field<Object>(unit, flight, "requested")) == order.requested
            && Local(order.home, "request") == order.afterRequest, phase + " incorrect or repeated draw");
        Require(Pool(order.home) == order.afterDebit, phase + " origin debit");
        const Cargo onboard{Cents(state.Field<double>(unit, flight, "supplies")),
            Cents(state.Field<double>(unit, flight, "fuel"))};
        const auto& delivered = state.Field<Object>(unit, flight, "delivered");
        if (phase == "outbound")
        {
            Require(onboard == order.carried && delivered.empty()
                && Pool(order.target) == order.beforeDelivery, "outbound payload lost or delivered early");
        }
        else
        {
            Require(onboard == Cargo{} && Amounts(delivered) == order.carried
                && Pool(order.target) == order.afterDelivery, phase + " missing or duplicate delivery");
        }
        if (phase != "completed")
        {
            const auto destination = phase == "outbound" ? order.target : order.home;
            Require(state.Field<std::string>(unit, Scenario::movement, "status") == "moving"
                && state.Field<std::string>(unit, Scenario::transport, "mission") == "air_move"
                && state.Field<Reference>(unit, Scenario::transport, "destination") == state.Reference(destination)
                && !state.Field<List>(unit, Scenario::movement, "route").empty(), phase + " missing air leg");
        }
        else
        {
            Require(reason == "delivered_and_returned"
                && state.Field<std::string>(unit, Scenario::mission, "phase") == "completed"
                && state.Field<std::string>(unit, Scenario::transport, "mission") == "none"
                && state.Field<std::string>(unit, Scenario::movement, "status") == "arrived"
                && state.Field<List>(unit, Scenario::movement, "route").empty()
                && state.Related(unit, Scenario::location) == std::vector<Entity>{order.home}, "return incomplete");
            for (const auto wing : order.wings)
                Require(state.Related(wing, Scenario::location) == std::vector<Entity>{order.home}, "wing did not return");
        }
    }

    void Fly(Sortie order, const std::string& tag) const
    {
        SelectTarget(order);
        const auto unit = order.unit;
        const auto departure = Now();
        const auto args = state.Arguments(unit, {order.actor, order.target, world});
        std::cout << "ASSEMBLY_AIR_SUPPLY_START " << tag << " unit=" << unit.value << " wings=" << order.wings.size()
                  << " origin=" << Site(order.home) << " target=" << Site(order.target) << " cap_cents=" << order.cap
                  << " requested=" << order.requested[0] << "/" << order.requested[1]
                  << " loaded=" << order.carried[0] << "/" << order.carried[1] << std::endl;
        state.Predicate(start, state.Arguments(unit, {order.actor, order.home, world}), false);
        state.Predicate(start, args, true);
        state.Apply(start, args);
        Verify(order, "outbound");
        Require(state.Field<std::string>(unit, flight, "reason") == "payload_in_flight"
            && state.Related(unit, Scenario::location) == std::vector<Entity>{order.home}
            && state.Field<Integer>(unit, flight, "last_units") == departure, "launch skipped movement");
        state.Predicate(start, args, false);

        const auto advance = [&] {
            Require((Now() + 1) / 24 == departure / 24, "sortie did not finish before next settlement");
            state.AdvanceHour();
        };
        advance();
        Verify(order, "outbound");
        const auto inFlight = Now();
        const auto position = state.Related(unit, Scenario::location);
        const auto progress = state.Field<double>(unit, Scenario::movement, "progress");
        const auto steps = state.Field<Integer>(unit, Scenario::movement, "steps");
        const auto route = state.Field<List>(unit, Scenario::movement, "route");
        Require(position.size() == 1 && position.front() != order.target && (progress > 0.0 || steps > 0),
            "expected real progress before reload");
        Load(Snapshot());
        Verify(order, "outbound");
        Require(Now() == inFlight && state.Field<Integer>(unit, flight, "last_units") == inFlight
            && state.Related(unit, Scenario::location) == position
            && state.Field<double>(unit, Scenario::movement, "progress") == progress
            && state.Field<Integer>(unit, Scenario::movement, "steps") == steps
            && state.Field<List>(unit, Scenario::movement, "route") == route, "flight changed across reload");

        while (state.Field<std::string>(unit, flight, "phase") == "outbound")
        {
            advance();
            if (state.Field<std::string>(unit, flight, "phase") == "outbound") Verify(order, "outbound");
        }
        Verify(order, "returning");
        Require(state.Field<std::string>(unit, flight, "reason") == "return_requested"
            && state.Related(unit, Scenario::location) == std::vector<Entity>{order.target},
            "cargo released away from destination");
        const auto arrival = Now();
        const auto repeated = state.engine.ApplyContextProgram(kernel::StableContextProgramId("dillen.force.air_supply::advance"),
            std::nullopt, state.Arguments(world, {}), state.engine.Query().Tick(), state.commandPolicy);
        Require(static_cast<bool>(repeated), "repeat arrival hour: " + repeated.effects.message);
        Verify(order, "returning");
        while (state.Field<std::string>(unit, flight, "phase") == "returning")
        {
            advance();
            if (state.Field<std::string>(unit, flight, "phase") == "returning") Verify(order, "returning");
        }
        Verify(order, "completed");
        std::cout << "ASSEMBLY_AIR_SUPPLY_RETURN " << tag << " outbound_hours=" << arrival - departure
                  << " return_hours=" << Now() - arrival << " reload=ok delivered_once=ok" << std::endl;
    }
};

inline bool Check(host::StandaloneSession& session, const Countries& countries, std::uint64_t worldId,
    const kernel::AlgorithmExecutionPolicy& policy, const kernel::AlgorithmExecutionPolicy& commandPolicy,
    const Save& opening = {})
{
    const char* stage = "opening";
    try
    {
        world::AuthoritativeWorld branch;
        runtime::KernelRuntime sandbox(branch, session.Runtime().Catalog(), runtime::WorldEventRetention::DispatchOnly);
        const Scenario state{sandbox, policy, commandPolicy};
        const Cases cases{state, session.StaticDefinitions(), Entity{worldId}};
        if (opening.empty())
        {
            Save bytes;
            Require(static_cast<bool>(persistence::RuntimePersistenceService{}.Save(session.Runtime(), bytes)), "save opening");
            cases.Load(bytes);
        }
        else cases.Load(opening);
        stage = "daily supply";
        cases.AuthorizeDay();
        const auto day = cases.Snapshot();
        stage = "GER_DayOfInfamy.txt:3286";
        cases.Fly(cases.Formation(countries.at("GER"), "GER", 1861, {3286}), "GER");
        stage = "JAP_DayOfInfamy.txt:1956";
        cases.Load(day);
        cases.Fly(cases.Formation(countries.at("JAP"), "JAP", 6236, {1956, 1957}), "JAP");
        std::cout << "ASSEMBLY_AIR_SUPPLY_OK" << std::endl;
        return true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_AIR_SUPPLY_FAILED " << stage << " " << error.what() << std::endl;
        return false;
    }
}

}
