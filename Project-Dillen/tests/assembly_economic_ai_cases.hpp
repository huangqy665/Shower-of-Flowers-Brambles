#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include "assembly_diplomacy_acceptance.hpp"
#include "authoritative_world.hpp"
#include "fixed_point.hpp"

namespace dillen::tests::assembly_economic_ai {

using assembly_diplomacy::Countries;
using assembly_diplomacy::Entity;
using assembly_diplomacy::Require;
using assembly_diplomacy::Save;
using assembly_diplomacy::Scenario;
using assembly_diplomacy::Value;
using Integer = std::int64_t;
using Object = Value::Object;
using List = Value::List;

inline constexpr auto projects = "dillen.country.projects";
inline constexpr auto leadership = "dillen.country.political_leadership";
inline constexpr auto supply = "dillen.country.supply";
inline constexpr auto production = "dillen.country.production";
inline constexpr auto convoys = "dillen.country.convoys";
inline constexpr auto ai = "dillen.country.ai";
inline constexpr auto technologyTick = "dillen.ai.lua.research::tick";
inline constexpr auto productionTick = "dillen.ai.lua.production::tick";

inline const Object& Fields(const Value& value) { return std::get<Object>(value.data); }
inline Integer Number(const Value& value) { return std::get<Integer>(value.data); }

inline const kernel::AlgorithmExecutionPolicy& Execution(const Scenario& state, const char* type,
    const char* name, const char* algorithm)
{
    const auto& catalog = state.engine.Catalog();
    const auto* definition = catalog.FindDefinition(kernel::StableMechanismDefinitionId(
        kernel::StableMechanismTypeId(type), name));
    Require(definition && definition->algorithm == kernel::StableAlgorithmId(algorithm), name);
    const auto* descriptor = catalog.FindAlgorithm(definition->algorithm, definition->algorithmVersion);
    Require(descriptor != nullptr, algorithm);
    return descriptor->executionPolicy;
}

inline void Delegate(const Scenario& state, Entity player, Integer mode)
{
    auto arguments = state.Arguments(player, {});
    arguments.inputs["mode"] = Value(mode);
    const auto result = state.engine.ApplyContextProgram(kernel::StableContextProgramId("dillen.ai.control::technology"),
        std::nullopt, arguments, state.engine.Query().Tick(), state.commandPolicy);
    Require(result && state.Field(player, "dillen.country.ai", "technology") == Value(mode),
        "technology delegation: " + result.precondition.message + " " + result.effects.message);
}

inline std::string Research(const Scenario& minister, Entity country, bool british)
{
    const auto previous = std::get<List>(minister.Field(country, projects, "research").data);
    const auto levels = minister.Field(country, projects, "levels");
    const auto progress = Fields(minister.Field(country, projects, "research_progress"));
    auto next = Number(minister.Field(country, projects, "next_id"));
    minister.Apply(technologyTick, country, {minister.world});
    const auto& queue = std::get<List>(minister.Field(country, projects, "research").data);
    Require(queue.size() > previous.size() && minister.Field(country, projects, "levels") == levels,
        "research minister must queue, not grant, a technology");
    const std::set<std::string> ignored{"heavy_tank_brigade", "heavy_tank_gun", "heavy_tank_engine",
        "heavy_tank_armour", "heavy_tank_reliability", "super_heavy_tank_brigade", "super_heavy_tank_gun",
        "super_heavy_tank_engine", "super_heavy_tank_armour", "super_heavy_tank_reliability",
        "rocket_art", "rocket_art_ammo", "rocket_carriage_sights", "guerilla_warfare", "large_formations"};
    std::set<std::string> seen;
    for (std::size_t index = 0; index < queue.size(); ++index)
    {
        const auto& row = Fields(queue[index]);
        const auto& key = std::get<std::string>(row.at("key").data);
        Require(!key.empty() && seen.insert(key).second, "duplicate research: " + key);
        if (index < previous.size())
        {
            Require(queue[index] == previous[index], "research changed existing queue");
            continue;
        }
        Require(!british || !ignored.count(key), "ENG ignored technology selected: " + key);
        Require(Number(row.at("id")) == next++
            && row.at("progress") == (progress.count(key) ? progress.at(key) : Value(0.0))
            && !Fields(minister.Field(country, projects, "research_progress")).count(key), "research admission: " + key);
    }
    Require(Number(minister.Field(country, projects, "next_id")) == next, "research sequence");
    return std::get<std::string>(Fields(queue[previous.size()]).at("key").data);
}

inline void Player(const Scenario& state, const Scenario& minister, Entity player)
{
    const auto queue = state.Field(player, projects, "research");
    const auto allocation = state.Field(player, leadership, "allocation");
    const auto lines = state.Field(player, projects, "production");
    const auto amounts = state.Field(player, "dillen.country.stockpiles", "amounts");
    const auto pressure = state.Field(player, ai, "minister_desperation");
    minister.Apply(technologyTick, player, {state.world}, nullptr, false);
    const auto manual = state.engine.ApplyContextProgram(kernel::StableContextProgramId(productionTick), std::nullopt,
        state.Arguments(player, {state.world}), state.engine.Query().Tick(), minister.commandPolicy);
    Require(manual && state.Field(player, projects, "production") == lines
        && state.Field(player, ai, "minister_desperation") == pressure
        && state.Field(player, "dillen.country.stockpiles", "amounts") == amounts, "manual production mutated");
    Delegate(state, player, 3);
    minister.Apply(technologyTick, player, {state.world});
    const auto balanced = state.Field(player, leadership, "allocation");
    Require(state.Field(player, projects, "research") == queue
        && Fields(balanced).at("source") == Value("ai_tech_minister")
        && Number(Fields(balanced).at("revision")) == Number(Fields(allocation).at("revision")) + 1,
        "leadership-only delegation");
    Delegate(state, player, 2);
    Research(minister, player, false);
    Require(state.Field(player, leadership, "allocation") == balanced, "research-only changed leadership");
}

inline const List& Routes(const Scenario& state, Entity country)
{
    return std::get<List>(state.Field(country, convoys, "routes").data);
}

inline std::pair<Integer, Integer> Fleet(const Scenario& state, Entity country)
{
    auto ships = Number(state.Field(country, production, "convoys"));
    auto escorts = Number(state.Field(country, production, "escorts"));
    Require(ships >= 0 && escorts >= 0, "negative free ships");
    for (const auto& route : Routes(state, country))
    {
        const auto& row = Fields(route);
        const auto assigned = Number(row.at("ships")), guarded = Number(row.at("escorts"));
        Require(assigned >= 0 && guarded >= 0, "negative assigned ships");
        ships += assigned;
        escorts += guarded;
    }
    return {ships, escorts};
}

inline void Shipping(const Scenario& state, const Scenario& daily, Entity country)
{
    const auto fleet = Fleet(state, country);
    const auto refresh = [&] {
        daily.Apply("dillen.supply.convoys::refresh", country, {});
        const auto& work = Fields(state.Field(country, supply, "auto_work"));
        Require(state.Field(country, supply, "auto_convoy_status") == Value("ready")
            && work.at("phase") == Value("normal") && Number(work.at("transports_needed")) > 0
            && Number(work.at("transports_at_sharing")) == fleet.first && Number(work.at("escorts_owned")) == fleet.second
            && Fleet(state, country) == fleet, "automatic supply convoy sharing");
    };
    refresh();
    const auto routes = Routes(state, country);
    const auto assigned = [&](const Value& route) -> Integer {
        const auto& row = Fields(route);
        if (Fields(row.at("cargo")).at("supplies") != Value(true)) return 0;
        const Entity destination{std::get<kernel::MechanismReference>(row.at("destination").data).value};
        if (state.Field(destination, "dillen.supply.province", "root_assigned") != Value(true)
            || state.Field(destination, "dillen.supply.province", "root") != row.at("destination")) return 0;
        return Number(row.at("ships"));
    };
    const auto selected = std::max_element(routes.begin(), routes.end(),
        [&](const Value& left, const Value& right) { return assigned(left) < assigned(right); });
    Require(selected != routes.end() && assigned(*selected) > 0, "no assigned ENG supply route to an overseas depot");
    const auto& row = Fields(*selected);
    const Entity origin{std::get<kernel::MechanismReference>(row.at("origin").data).value};
    const Entity destination{std::get<kernel::MechanismReference>(row.at("destination").data).value};
    const auto next = Number(state.Field(country, convoys, "next_id"));
    const auto free = Number(state.Field(country, production, "convoys"));
    state.Apply("dillen.country.convoys::cancel", country, {origin, destination});
    Require(Fleet(state, country) == fleet && Routes(state, country).size() + 1 == routes.size()
        && Number(state.Field(country, production, "convoys")) == free + Number(row.at("ships")), "convoy refund");
    state.Apply("dillen.country.convoys::cancel", country, {origin, destination}, nullptr, false);
    refresh();
    const auto& work = Fields(state.Field(country, supply, "auto_work"));
    Require(Number(work.at("transports_on_convoys_at_sharing")) == fleet.first - free - Number(row.at("ships")),
        "expected the pre-sharing transport count");
    for (const auto& replacement : Routes(state, country))
    {
        const auto& line = Fields(replacement);
        if (line.at("destination") == row.at("destination") && Number(line.at("id")) >= next
            && Fields(line.at("cargo")).at("supplies") == Value(true) && line.at("route_valid") == Value(true)
            && Number(line.at("ships")) > 0 && Number(line.at("required_ships")) > 0) return;
    }
    Require(false, "automatic supply route not recreated");
}

inline Integer BritishTransportBatches(const Scenario& state, Entity country)
{
    const auto& catalog = state.engine.Catalog();
    const auto definition = kernel::StableStaticDefinitionId(kernel::StableStaticDefinitionTypeId(
        "dillen.production.convoy_definition"), "dillen.production.convoy_values");
    const auto slot = catalog.ResolveStaticDefinitionFieldSlot(definition, "batch_size");
    const auto* batch = slot ? catalog.FindStaticDefinitionValue(definition, *slot) : nullptr;
    Require(batch && Number(*batch) > 0, "missing convoy construction size");
    const auto& shared = Fields(state.Field(country, supply, "auto_work"));
    const auto assigned = Number(shared.at("transports_on_convoys_at_sharing"));
    const auto owned = Number(shared.at("transports_at_sharing"));
    Require(owned - Number(state.Field(country, production, "convoys")) > assigned, "no change at ship sharing");
    const auto needed = assigned + Number(shared.at("transports_needed"));
    const auto reserve = std::clamp<Integer>((needed + 5) / 10, 100, 200);
    Integer batches = (needed + reserve - owned + Number(*batch) - 1) / Number(*batch);
    for (const auto& line : std::get<List>(state.Field(country, projects, "production").data))
        if (Fields(line).at("kind") == Value("convoy")) batches -= Number(Fields(line).at("remaining"));
    return batches;
}

inline Integer Produce(const Scenario& minister, Entity country)
{
    const auto first = Number(minister.Field(country, projects, "next_id"));
    const auto fleet = Fleet(minister, country);
    auto previous = Fields(minister.Field(country, "dillen.country.stockpiles", "amounts"));
    const auto requested = BritishTransportBatches(minister, country);
    Require(Number(minister.Field(country, ai, "minister_desperation")) < 0, "unexpected opening minister review");
    minister.Apply(productionTick, country, {minister.world});
    Require(Number(minister.Field(country, ai, "minister_desperation")) == 0, "first peacetime minister review");
    auto current = Fields(minister.Field(country, "dillen.country.stockpiles", "amounts"));
    double charge = 0.0;
    Integer transportId = 0, ordered = 0;
    bool continued = false;
    std::set<Integer> ids;
    for (const auto& value : std::get<List>(minister.Field(country, projects, "production").data))
    {
        const auto& row = Fields(value);
        const auto id = Number(row.at("id"));
        Require(ids.insert(id).second, "duplicate production id");
        if (id < first) continue;
        const auto batches = Number(row.at("remaining"));
        const auto manpower = std::get<double>(row.at("manpower").data);
        Require(id < Number(minister.Field(country, projects, "next_id")) && row.at("state") == Value("queued")
            && row.at("progress") == Value(0.0) && batches > 0 && manpower >= 0.0, "invalid new order");
        charge += manpower * static_cast<double>(batches);
        if (row.at("kind") == Value("convoy"))
        {
            Require(row.at("key") == Value("convoy") && manpower == 0.0, "transport order");
            transportId = id;
            ordered += batches;
        }
        else continued = true;
    }
    Require(transportId > 0 && Fleet(minister, country) == fleet, "convoy production bypassed the queue");
    Require(ordered <= requested && (!continued || ordered == requested),
        "ENG convoy batches: requested " + std::to_string(requested) + " ordered " + std::to_string(ordered));
    const auto remaining = std::get<double>(current.at("manpower").data);
    Require(remaining >= 0 && std::abs(std::get<double>(previous.at("manpower").data) - remaining - charge) < 1e-8,
        "production manpower charge");
    previous.erase("manpower");
    current.erase("manpower");
    Require(previous == current, "production charged unrelated stocks");
    return transportId;
}

inline void Cancel(const Scenario& state, Entity country, Integer project)
{
    const auto queue = std::get<List>(state.Field(country, projects, "production").data);
    const auto fleet = Fleet(state, country);
    const auto stock = state.Field(country, "dillen.country.stockpiles", "amounts");
    auto arguments = state.Arguments(country, {state.world});
    arguments.inputs["request"] = Value(Object{{"project", Value(project)}});
    const auto cancel = [&] {
        return state.engine.ApplyContextProgram(kernel::StableContextProgramId("dillen.assembly.production::cancel_production"),
            std::nullopt, arguments, state.engine.Query().Tick(), state.commandPolicy);
    };
    const auto accepted = cancel();
    const auto& remaining = std::get<List>(state.Field(country, projects, "production").data);
    Require(accepted && remaining.size() + 1 == queue.size() && Fleet(state, country) == fleet
        && state.Field(country, "dillen.country.stockpiles", "amounts") == stock, "cancel AI convoy: " + accepted.effects.message);
    for (const auto& line : remaining)
        Require(Number(Fields(line).at("id")) != project, "cancelled the wrong production line");
    const auto saved = state.Checkpoint();
    const auto denied = cancel();
    Require(denied.status == runtime::SemanticTransactionStatus::EffectsRejected
        && denied.effects.message.find("required Trigger is not satisfied") != std::string::npos
        && state.Checkpoint() == saved, "stale cancellation: " + denied.effects.message);
}

inline double StoredShare(Integer q15)
{
    const auto numerator = kernel::IntegerToInternal(q15);
    const auto denominator = kernel::DecimalToInternal(32768.0);
    Require(numerator && denominator, "invalid Q15 operands");
    const auto ratio = kernel::FixedDivide(numerator.scaled, denominator.scaled);
    double stored = 0.0;
    Require(ratio && kernel::InternalToStorage(ratio.scaled, stored), "invalid Q15 storage conversion");
    return stored;
}

inline void CheckSpending(const Scenario& state, Entity country, const std::string& tag, bool applied)
{
    const auto& journal = Fields(state.Field(country, "dillen.country.daily", "production_spending"));
    Require(journal.count("upkeep") != 0, tag + " missing IC journal");
    const auto& book = Fields(journal.at("upkeep"));
    Require(book.at("day") == journal.at("day") && book.at("apply") == Value(applied),
        tag + " mismatched IC journal day or phase");
    for (const auto* key : {"upgrade_spent_raw", "reinforcement_spent_raw", "reinforcement_used_raw", "supply_spent_raw"})
        Require(book.at(key) == journal.at(key) && Number(book.at(key)) >= 0 && (applied || Number(book.at(key)) == 0),
            tag + " inconsistent posted IC or manpower: " + key);
    for (const auto* branch : {"upgrade", "reinforcement"})
    {
        const auto prefix = std::string(branch);
        const auto known = Number(book.at(prefix + "_gaps")) == 0;
        const auto key = prefix + "_need_raw";
        Require(known == (book.count(key) != 0) && (!known || Number(book.at(key)) >= 0),
            tag + " incomplete IC quote presented as demand: " + prefix);
    }
    if (book.count("supplies_q15"))
        Require(Number(book.at("supply_need_raw")) == Number(book.at("supplies_q15")) * 1000 / 32768,
            tag + " supply quote disagrees with Q15");
    else
        Require(!book.count("supply_need_raw"), tag + " invented supply quote");
    const auto charged = Number(book.at("consumer_charge_raw")) + Number(book.at("supply_charge_raw"))
        + Number(book.at("reinforcement_charge_raw")) + Number(book.at("upgrade_charge_raw"))
        + Number(journal.at("production_spent_raw"));
    const auto rare = Number(book.at("consumer_charge_raw")) / 2 + Number(book.at("production_rare_raw"))
        + Number(book.at("supply_charge_raw")) / 2 + Number(book.at("reinforcement_rare_raw"))
        + Number(book.at("upgrade_charge_raw")) / 2;
    const auto& cost = Fields(book.at("stock_cost_raw"));
    Require(Number(cost.at("energy")) == 2 * charged && Number(cost.at("metal")) == charged
        && Number(cost.at("rare_materials")) == rare && (applied || charged == 0),
        tag + " IC resource charges include unused or free shares");
    Require(Number(book.at("upgrade_charge_raw")) == std::max<Integer>(0,
        Number(book.at("upgrade_spent_raw")) - Number(book.at("upgrade_free_raw"))),
        tag + " incorrect upgrade free share");
    for (const auto* key : {"supply_need_raw", "upgrade_need_raw", "reinforcement_need_raw"})
        Require(book.count(key) != 0, tag + (applied ? " daily IC quote missing " : " opening IC quote missing ") + key);
}

inline void SetSliderLocks(const Scenario& state, Entity player, Integer previous, Integer mask, bool allowed = true)
{
    auto expected = Fields(state.Field(player, supply, "allocation"));
    if (allowed) expected.insert_or_assign("ic_slider_locks", Value(mask));
    auto arguments = state.Arguments(player, {state.world});
    arguments.inputs["request"] = Value(Object{{"previous", Value(previous)}, {"mask", Value(mask)}});
    const auto result = state.engine.ApplyContextProgram(kernel::StableContextProgramId("dillen.assembly.production::set_ic_locks"),
        std::nullopt, arguments, state.engine.Query().Tick(), state.commandPolicy);
    const bool success = allowed ? static_cast<bool>(result) : result.status == runtime::SemanticTransactionStatus::EffectsRejected;
    Require(success && Fields(state.Field(player, supply, "allocation")) == expected,
        "IC lock " + std::to_string(previous) + " -> " + std::to_string(mask) + ": " + result.effects.message);
}

inline void SliderCommands(const Scenario& state, Entity player)
{
    const auto capacity = std::get<double>(state.Field(player, "dillen.country.daily", "available_ic").data);
    const auto distribute = [&](Integer locks, Integer upgrades, bool pin) {
        constexpr Integer stride = 66000;
        const Integer lower = (32768 - upgrades + (pin ? stride : 0)) * stride * stride;
        auto arguments = state.Arguments(player, {state.world});
        arguments.inputs["request"] = Value(Object{
            {"capacity", Value(static_cast<Integer>(std::llround(capacity * 1000)))}, {"locks", Value(locks)},
            {"lower", Value(lower)}, {"upper", Value(upgrades * stride * stride)}, {"changed", Value(true)}});
        return state.engine.ApplyContextProgram(kernel::StableContextProgramId("dillen.assembly.production::set_ic_distribution"),
            std::nullopt, arguments, state.engine.Query().Tick(), state.commandPolicy);
    };
    const auto pinned = distribute(0, 0, true);
    const auto allocation = state.Field(player, supply, "allocation");
    Require(pinned && Number(Fields(allocation).at("ic_slider_locks")) == 1
        && Number(Fields(allocation).at("upgrade_q15")) == 0, "pin zero IC: " + pinned.effects.message);
    const auto blocked = distribute(1, 1024, false);
    Require(blocked.status == runtime::SemanticTransactionStatus::EffectsRejected
        && state.Field(player, supply, "allocation") == allocation, "locked IC changed during manual adjustment");
    SetSliderLocks(state, player, 0, 1, false);
    SetSliderLocks(state, player, 1, 7, false);
    SetSliderLocks(state, player, 1, 5);
    SetSliderLocks(state, player, 5, 4);
    const auto manual = distribute(4, 1024, false);
    const auto& adjusted = Fields(state.Field(player, supply, "allocation"));
    Require(manual && Number(adjusted.at("ic_slider_locks")) == 4 && Number(adjusted.at("upgrade_q15")) == 1024
        && Number(adjusted.at("supplies_q15")) == 0 && Number(adjusted.at("production_q15")) == 31744,
        "manual IC after unlock: " + manual.effects.message);
}


inline void Day(const Scenario& state, Entity player)
{
    std::map<Entity, Integer> first;
    std::size_t previews = 0, settlements = 0;
    for (const auto& entry : state.countries)
        if (state.Field(entry.second, "dillen.country.lifecycle", "active") == Value(true))
        {
            first.emplace(entry.second, Number(state.Field(entry.second, projects, "next_id")));
            CheckSpending(state, entry.second, entry.first, false);
            ++previews;
        }
    Require(previews >= 7, "too few complete opening IC quotes");
    for (unsigned hour = 0; hour < 24; ++hour)
    {
        const auto tick = state.engine.Query().Tick() + 1;
        const auto result = state.engine.RunTick(tick);
        Require(result && result.tick == tick && state.engine.Query().Tick() == tick, "tick " + std::to_string(tick));
        for (const auto& call : state.engine.LastTickAlgorithms().invocations)
        {
            if (call) continue;
            const auto* source = state.engine.Catalog().SourceProvenance().FindDocument(call.sourceSpan.begin.source);
            throw std::runtime_error("tick " + std::to_string(tick) + " source="
                + (source ? source->canonicalPath : std::to_string(call.sourceSpan.begin.source))
                + ":" + std::to_string(call.sourceSpan.begin.line) + " instructions="
                + std::to_string(call.budget.instructionsConsumed) + ": " + call.message);
        }
    }
    std::size_t posted = 0, research = 0, shipping = 0, buildings = 0, military = 0, treasuries = 0;
    const auto& relations = state.engine.Query().Relations();
    const auto seat = kernel::StableRelationTypeId("dillen.country.acting_capital");
    for (const auto& [tag, country] : state.countries)
    {
        if (!first.count(country)) continue;
        if (state.Field(country, "dillen.country.lifecycle", "active") == Value(true))
        {
            CheckSpending(state, country, tag, true);
            ++settlements;
        }
        const auto& funds = Fields(state.Field(country, "dillen.country.stockpiles", "amounts"));
        for (const auto edge : relations.Outgoing(seat, country))
        {
            const auto* capital = relations.Find(edge);
            if (!capital || !funds.count("money")
                || state.Field(capital->target, "dillen.supply.province", "capital_alias") != Value(true)) continue;
            const auto held = std::get<double>(funds.at("money").data);
            const auto carry = funds.count("money_remainder_milli") ? Number(funds.at("money_remainder_milli")) : 0;
            Require(held >= 0.0 && held <= 99999.0 && carry >= 0 && carry < 10 && (held < 99999.0 || !carry),
                tag + " daily treasury outside balance limits: " + std::to_string(held) + " carry=" + std::to_string(carry));
            ++treasuries;
        }
        const auto automated = country != player && state.Field(country, "dillen.country.control", "ai") == Value(true);
        for (const auto& value : std::get<List>(state.Field(country, projects, "research").data))
            if (automated && Number(Fields(value).at("id")) >= first.at(country)) ++research;
        for (const auto& value : std::get<List>(state.Field(country, projects, "production").data))
        {
            const auto& line = Fields(value);
            if (!automated || Number(line.at("id")) < first.at(country)) continue;
            Require(Number(state.Field(country, ai, "minister_desperation")) >= 0, tag + " production before minister review");
            const auto& kind = line.at("kind");
            if (kind == Value("convoy") || kind == Value("escort")) ++shipping;
            else if (kind == Value("building")) ++buildings;
            else if (kind == Value("military")) ++military;
        }
        const auto& allocation = Fields(state.Field(country, supply, "allocation"));
        if (!allocation.count("ic_budget")) continue;
        const auto& shares = Fields(allocation.at("ic_budget"));
        const bool seeded = !allocation.count("day") && !allocation.count("remainder_q15");
        const auto& source = seeded
            ? Fields(state.Field(country, "dillen.country.startup_supplies", "allocation")) : allocation;
        Integer total = 0;
        for (const auto* key : {"lend_lease_q15", "consumer_goods_q15", "production_q15", "supplies_q15",
                 "reinforcement_q15", "upgrade_q15"})
        {
            const auto part = Number(shares.at(key));
            Require(part >= 0 && part <= 32768 && shares.at(key) == source.at(key),
                tag + " " + key + " budget=" + std::to_string(part) + " allocation=" + std::to_string(Number(source.at(key))));
            total += part;
        }
        if (seeded)
        {
            Require(total + Number(source.at("remainder_q15")) == 32768
                && state.Field(country, projects, "production_share") == Value(StoredShare(Number(shares.at("production_q15"))))
                && allocation.at("supplies_share") == Value(StoredShare(Number(shares.at("supplies_q15")))),
                tag + " opening IC shares changed without an allocation command");
            continue;
        }
        const auto& sources = Fields(state.Field(country, "dillen.country.daily", "economy_sources"));
        const auto day = Number(allocation.at("day")), sourceDay = Number(sources.at("day"));
        const auto remainder = Number(allocation.at("remainder_q15"));
        const auto output = Number(shares.at("production_q15")), supplies = Number(shares.at("supplies_q15"));
        const auto expectedOutput = StoredShare(output), expectedSupplies = StoredShare(supplies);
        const auto& outputShare = state.Field(country, projects, "production_share");
        const auto& suppliesShare = allocation.at("supplies_share");
        const auto valid = automated && day == sourceDay + 1 && total == 32768 && remainder == 0
            && outputShare == Value(expectedOutput) && suppliesShare == Value(expectedSupplies);
        if (!valid || tag == "ENG")
            std::cout << "ASSEMBLY_ECONOMIC_AI_ALLOCATION " << tag << " automated=" << automated
                << " source_day=" << sourceDay << " allocation_day=" << day << " total=" << total
                << " remainder=" << remainder << " production_q15=" << output
                << " production=" << std::get<double>(outputShare.data) << " expected_production=" << expectedOutput
                << " supplies_q15=" << supplies << " supplies=" << std::get<double>(suppliesShare.data)
                << " expected_supplies=" << expectedSupplies << std::endl;
        Require(valid, tag + " daily production allocation");
        ++posted;
    }
    Require(treasuries > 0, "missing capital stockpile checks");
    Require(settlements >= 7, "too few complete daily IC quotes");
    std::cout << "ASSEMBLY_IC_SPENDING opening=" << previews << " daily=" << settlements << std::endl;
    std::cout << "ASSEMBLY_ECONOMIC_AI daily_allocations=" << posted << " treasuries=" << treasuries << " research=" << research
        << " shipping=" << shipping << " buildings=" << buildings << " military=" << military << std::endl;
    Require(posted > 0 && research > 0 && shipping + buildings + military > 0, "missing scheduled economic AI output");
}

inline bool Check(host::StandaloneSession& session, const Countries& countries, std::uint64_t worldId,
    const kernel::AlgorithmExecutionPolicy& policy, const kernel::AlgorithmExecutionPolicy& commandPolicy, const Save& opening)
{
    const char* stage = "initialize";
    try
    {
        world::AuthoritativeWorld branch;
        runtime::KernelRuntime sandbox(branch, session.Runtime().Catalog(), runtime::WorldEventRetention::DispatchOnly);
        const Scenario state{sandbox, policy, countries, Entity{worldId}, commandPolicy};
        const Scenario minister{sandbox, policy, countries, state.world,
            Execution(state, "dillen.ai.scheduler", "dillen.ai.default", "dillen.ai.tick")};
        const Scenario daily{sandbox, policy, countries, state.world,
            Execution(state, "dillen.world.daily", "dillen.world.daily.default", "dillen.world.daily_update")};
        const auto player = countries.at("GER"), country = countries.at("ENG");
        state.Reload(opening);
        state.Apply("dillen.ai.session::initialize", state.world, {player});
        Require(state.Field(player, "dillen.country.control", "ai") == Value(false)
            && state.Field(country, "dillen.country.control", "ai") == Value(true), "player/AI ownership");
        const auto initialized = state.Checkpoint();
        stage = "delegation";
        Player(state, minister, player);
        stage = "IC slider commands";
        SliderCommands(state, player);
        state.Reload(initialized);
        stage = "shipping";
        Shipping(state, daily, country);
        stage = "production";
        const auto transportId = Produce(minister, country);
        stage = "research";
        const auto key = Research(minister, country, true);
        const auto ordered = state.Checkpoint();
        stage = "duplicate";
        auto arguments = state.Arguments(country, {});
        arguments.inputs["request"] = Value(Object{{"key", Value(key)}});
        const auto rejected = sandbox.ApplyContextProgram(kernel::StableContextProgramId("dillen.assembly.research::queue_research"),
            std::nullopt, arguments, sandbox.Query().Tick(), commandPolicy);
        Require(rejected.status == runtime::SemanticTransactionStatus::EffectsRejected
            && rejected.effects.message.find("required Trigger is not satisfied") != std::string::npos
            && state.Checkpoint() == ordered, "duplicate " + key + ": " + rejected.effects.message);
        stage = "cancel";
        Cancel(state, country, transportId);
        stage = "replay";
        state.Reload(initialized);
        Shipping(state, daily, country);
        Require(Produce(minister, country) == transportId && Research(minister, country, true) == key
            && state.Checkpoint() == ordered, "shipping or minister replay diverged");
        std::cout << "ASSEMBLY_ECONOMIC_AI_COMMANDS supply_route=restored convoy=queued ENG_research=" << key
            << " delegation=ok duplicate=denied replay=ok" << std::endl;
        stage = "daily";
        state.Reload(initialized);
        for (Integer bit = 1; bit <= 32; bit *= 2)
            SetSliderLocks(state, player, bit - 1, 2 * bit - 1);
        Day(state, player);
        stage = "IC slider locks after daily";
        for (Integer bit = 32; bit > 0; bit /= 2)
            SetSliderLocks(state, player, 2 * bit - 1, bit - 1);
        std::cout << "ASSEMBLY_ECONOMIC_AI daily=ok" << std::endl;
        return true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_ECONOMIC_AI_FAILED " << stage << " " << error.what() << std::endl;
        return false;
    }
}

}
