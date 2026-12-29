#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <iostream>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>

#include "mechanism_ids.hpp"
#include "mechanism_value.hpp"
#include "runtime_persistence.hpp"
#include "standalone_session.hpp"

namespace dillen::tests::assembly_exile_pool {

using Integer = std::int64_t;
using Entity = kernel::EntityId;
using Object = kernel::MechanismValue::Object;
using Reference = kernel::MechanismReference;

inline constexpr auto national = "dillen.country.supply";
inline constexpr auto lifecycle = "dillen.country.lifecycle";
inline constexpr auto supplyWorld = "dillen.supply.world";
inline constexpr Integer limit = (std::numeric_limits<Integer>::max)() / 10000;

template<class Type>
const Type& Read(const Object& object, const std::string& key)
{
    const auto* entry = object.get(key);
    const auto* value = entry ? std::get_if<Type>(&entry->data) : nullptr;
    if (!value) throw std::runtime_error("missing or mistyped exile pool field: " + key);
    return *value;
}

inline Integer Cents(const Object& pool, const std::string& key, bool signedDemand = false)
{
    const auto amount = Read<double>(pool, key);
    if (!std::isfinite(amount) || (amount < 0 && !signedDemand) || std::abs(amount) * 100.0 > static_cast<double>(limit))
        throw std::runtime_error("invalid exile pool quantity: " + key);
    const auto cents = std::llround(amount * 100.0);
    if (static_cast<double>(cents) / 100.0 != amount)
        throw std::runtime_error("unrepresentable exile pool quantity: " + key);
    return cents;
}

inline Entity Link(const Object& receipt, const char* key, const char* type)
{
    const auto& link = Read<Reference>(receipt, key);
    if (link.kind != kernel::MechanismReferenceKind::Entity || !link.value
        || link.type != kernel::StableEntityTypeId(type).value)
        throw std::runtime_error(std::string("invalid exile pool reference: ") + key);
    return Entity{link.value};
}

template<class Scenario>
Entity CheckCredit(const Scenario& state, Entity sender, const Object& receipt, const std::string& tag)
{
    const auto seat = Link(receipt, "seat", "dillen.map.region");
    if (Link(receipt, "sender", "dillen.country") != sender || state.One(sender, "dillen.country.acting_capital") != seat)
        throw std::runtime_error(tag + " exile seat does not match sender");
    const auto& kind = Read<std::string>(receipt, "pool_kind");
    if (kind == "capital_alias")
    {
        const auto holder = Link(receipt, "pool_country", "dillen.country");
        if (holder == sender || state.One(seat, "dillen.country.controls_region", true) != holder
            || state.One(holder, "dillen.country.acting_capital") != seat)
            throw std::runtime_error(tag + " incorrect exile seat alias");
    }
    else if (kind != "province" || receipt.get("pool_country"))
        throw std::runtime_error(tag + " invalid exile seat pool");
    const bool opening = Read<std::string>(receipt, "kind") == "opening_unit_goods";
    for (const std::string good : {"supplies", "fuel"})
        if (Cents(Read<Object>(receipt, "pool_before"), good) + Cents(receipt, good, opening && good == "supplies")
            != Cents(Read<Object>(receipt, "pool_after"), good))
            throw std::runtime_error(tag + " exile seat credit mismatch: " + good);
    return seat;
}

template<class Scenario>
void CheckOpening(const Scenario& state, bool requireExile = false)
{
    const auto day = state.template Field<Integer>(state.world, supplyWorld, "warmup_day");
    std::size_t exiles = 0, grants = 0, gaps = 0;
    const auto& entities = state.session.Runtime().Query().Entities();
    for (const auto country : entities.FindByType(kernel::StableEntityTypeId("dillen.country")))
    {
        const auto& inputs = state.template Field<Object>(country, national, "inputs");
        const auto& ledger = Read<Object>(inputs, "received_from_exiles");
        if (Read<Integer>(ledger, "day") != day || Read<Integer>(ledger, "count") != 0
            || Cents(ledger, "supplies") || Cents(ledger, "fuel") || inputs.get("exile_delivery") || inputs.get("exile_handover"))
            throw std::runtime_error("opening grant posted as daily exile income on " + std::to_string(country.value));
        if (!state.template Field<bool>(country, lifecycle, "government_in_exile")
            || !state.template Field<bool>(country, lifecycle, "active")) continue;
        const auto& tag = state.template Field<std::string>(country, "dillen.country.identity", "source_tag");
        if (tag == "REB") continue;
        ++exiles;
        const auto& applied = state.template Field<Object>(country, national, "startup_applied");
        const auto& pool = Read<Object>(applied, "exile_pool");
        if (day < 0 || Read<Integer>(pool, "day") != day || Read<std::string>(pool, "source") != "pool_in_exile")
            throw std::runtime_error(tag + " invalid exile opening pool");
        const bool bound = Read<std::string>(pool, "status") == "bound";
        const auto status = bound ? Read<std::string>(Read<Object>(pool, "unit_goods"), "status") : "unbound";
        if (!bound || status == "missing_unit_goods_sources" || status == "missing_seat_pool" || status == "insufficient_seat_stock")
        {
            if (state.template Field<bool>(country, national, "warmup_completed")
                || !state.template Field<Object>(country, national, "warmup_missing").get("exile_pool"))
                throw std::runtime_error(tag + " unresolved exile pool passed opening checks");
            ++gaps;
            continue;
        }
        for (const std::string good : {"supplies", "fuel"})
        {
            const auto& source = Read<std::string>(Read<Object>(applied, good), "source");
            const auto initial = Cents(Read<Object>(pool, "initial"), good);
            if (source == "normal_newgame_004D6230" || (source == "empty_exile_pool" && initial))
                throw std::runtime_error(tag + " unit goods seeded into private pool: " + good);
        }
        const auto& grant = Read<Object>(pool, "unit_goods");
        if (status == "empty_order_of_battle")
        {
            if (!state.Related(country, "dillen.country.owns_region").empty()
                || Cents(grant, "supplies") || Cents(grant, "fuel"))
                throw std::runtime_error(tag + " unexpected landless OOB grant");
            for (const auto unit : state.Related(country, "dillen.country.force_node"))
            {
                const auto& kind = state.template Field<std::string>(unit, "dillen.force.node", "kind");
                if (kind == "regiment" || kind == "ship" || kind == "wing"
                    || state.template Field<Object>(unit, "dillen.force.node", "values").get("type"))
                    throw std::runtime_error(tag + " landless exile with unmeasured units");
            }
            continue;
        }
        if (status == "no_acting_capital" && state.Related(country, "dillen.country.acting_capital").empty()) continue;
        if (status != "credited" || Read<std::string>(grant, "kind") != "opening_unit_goods"
            || Read<Integer>(grant, "day") != day)
            throw std::runtime_error(tag + " invalid opening unit grant");
        CheckCredit(state, country, grant, tag);
        const auto& work = state.template Field<Object>(country, national, "startup_work");
        const auto days = Read<Integer>(work, "days");
        for (const std::string good : {"supplies", "fuel"})
        {
            const auto raw = Read<Integer>(work, good + "_raw");
            if (days <= 0 || days != Read<Integer>(grant, "days") || raw < -limit / days || raw > limit / days
                || (raw < 0 && good != "supplies")
                || (raw * days + (raw < 0 ? -5 : 5)) / 10 != Cents(grant, good, good == "supplies"))
                throw std::runtime_error(tag + " incorrect opening unit grant: " + good);
        }
        ++grants;
    }
    std::cout << "ASSEMBLY_EXILE_OPENING day=" << day << " exiles=" << exiles << " grants=" << grants
              << " gaps=" << gaps << std::endl;
    if (requireExile && (!exiles || gaps)) throw std::runtime_error("no complete exile opening sample");
}

inline constexpr auto deliveryLibrary = "game.supply.sources";
inline constexpr auto deliveryOperator = "record_refinery_available_ic";

inline void ConfigureDelivery(host::StandaloneSessionConfig& config)
{
    config.rulesets.nativeCommandGroups.push_back(
        {"game.supply.convoys", "dillen.supply.convoys", deliveryLibrary, {deliveryOperator}});
}

template<class Scenario>
void CheckDelivery(const Scenario& state, const std::string& senderTag = {})
{
    const auto* command = state.session.FindNativeEffectCommand(deliveryLibrary, deliveryOperator);
    if (!command) throw std::runtime_error("call ConfigureDelivery before preparing the exile session");
    kernel::AlgorithmSemanticContextTransaction transaction;
    kernel::AlgorithmSemanticBuildReport report;
    if (!authoring::ResolveNativeEffectCommand(*command, {kernel::MechanismValue(true)},
            state.session.Catalog(), transaction, report))
        throw std::runtime_error(std::string("cannot resolve exile delivery: ")
            + (report.issues.empty() ? deliveryOperator : report.issues.front().message));

    auto& engine = state.session.Runtime();
    const auto tick = engine.Query().Tick();
    const auto day = state.template Field<Integer>(state.world, supplyWorld, "warmup_day");
    const auto networkDay = state.template Field<Integer>(state.world, supplyWorld, "last_network_day");
    if (day < 0 || networkDay >= day || state.template Field<bool>(state.world, supplyWorld, "warmup_active"))
        throw std::runtime_error("exile delivery requires a finished opening before daily settlement");

    constexpr auto stocks = "dillen.country.stockpiles";
    constexpr auto province = "dillen.supply.province";
    const auto inputs = [&](Entity country) { return state.template Field<Object>(country, national, "inputs"); };
    const auto identity = [&](Entity country) {
        return state.template Field<std::string>(country, "dillen.country.identity", "source_tag");
    };
    const auto countries = engine.Query().Entities().FindByType(kernel::StableEntityTypeId("dillen.country"));
    const persistence::RuntimePersistenceService storage;
    persistence::RuntimeSaveImage opening;
    if (!storage.Capture(engine, opening)) throw std::runtime_error("cannot capture exile delivery opening");
    const auto restore = [&] {
        const auto revision = opening.worldRevision;
        if (!storage.Restore(engine, std::move(opening)) || engine.Query().Tick() != tick
            || engine.Query().Revision() != revision)
            throw std::runtime_error("cannot restore exile delivery opening");
    };
    std::size_t positive = 0;
    try
    {
        for (const auto sender : countries)
        {
            if (!state.template Field<bool>(sender, lifecycle, "active")
                || !state.template Field<bool>(sender, lifecycle, "government_in_exile")) continue;
            const auto tag = identity(sender);
            if (tag == "REB" || (!senderTag.empty() && tag != senderTag)) continue;
            const auto before = state.template Field<Object>(sender, stocks, "amounts");
            const auto available = state.template Field<double>(sender, "dillen.country.daily", "available_ic");
            if (!Cents(before, "supplies") && !Cents(before, "fuel") && (!Cents(before, "crude_oil") || available == 0.0))
                continue;
            const auto& pool = Read<Object>(state.template Field<Object>(sender, national, "startup_applied"), "exile_pool");
            const auto productionDay = state.template Field<Integer>(sender, national, "last_production_day");
            const auto distributionDay = state.template Field<Integer>(sender, national, "last_distribution_day");
            if (Read<std::string>(pool, "status") != "bound" || Read<std::string>(pool, "source") != "pool_in_exile"
                || Read<Integer>(pool, "day") != day || !before.get("energy") || !before.get("metal") || !before.get("rare_materials")
                || productionDay >= day || distributionDay >= day || state.template Field<Integer>(sender, national, "refinery_day") >= day
                || inputs(sender).get("exile_delivery") || inputs(sender).get("exile_handover"))
                throw std::runtime_error(tag + " missing or already settled exile delivery inputs");

            const auto seat = state.One(sender, "dillen.country.acting_capital");
            const auto host = state.One(seat, "dillen.country.controls_region", true);
            const auto alias = state.template Field<bool>(seat, province, "capital_alias");
            const auto recipient = [&] { return state.template Field<Object>(alias ? host : seat, alias ? stocks : province, "amounts"); };
            const auto ledger = [&] { return Read<Object>(inputs(host), "received_from_exiles"); };
            const auto poolBefore = recipient();
            const auto incomeBefore = ledger();
            const auto count = Read<Integer>(incomeBefore, "count");
            if (Read<Integer>(incomeBefore, "day") != day || count < 0 || count == (std::numeric_limits<Integer>::max)())
                throw std::runtime_error(tag + " invalid opening recipient ledger");

            const auto apply = [&] {
                const auto result = engine.ApplySemanticTransaction(transaction, state.Arguments(sender, {}), tick, state.policy);
                if (!result || engine.Query().Tick() != tick)
                    throw std::runtime_error(tag + " exile delivery at line " + std::to_string(result.effects.sourceSpan.begin.line)
                        + ": " + result.precondition.message + " " + result.effects.message);
            };
            apply();
            const auto posted = inputs(sender);
            const auto& receipt = Read<Object>(posted, "exile_handover");
            const auto& status = Read<std::string>(receipt, "status");
            if (posted.get("exile_delivery") || status != "settled" || Read<Integer>(receipt, "day") != day
                || Read<std::string>(receipt, "kind") != "daily_handover" || CheckCredit(state, sender, receipt, tag) != seat
                || Link(receipt, "host", "dillen.country") != host
                || Read<std::string>(receipt, "pool_kind") != (alias ? "capital_alias" : "province"))
                throw std::runtime_error(tag + " incomplete exile delivery: " + status);
            const auto refinery = state.template Field<Object>(sender, national, "refinery_receipt");
            const auto refined = Cents(refinery, "fuel");
            if (state.template Field<Integer>(sender, national, "refinery_ic_day") != day
                || state.template Field<double>(sender, national, "refinery_available_ic") != available
                || state.template Field<Integer>(sender, national, "refinery_day") != day || Read<Integer>(refinery, "day") != day
                || Read<std::string>(refinery, "source") != "native_004F19F0" || Link(refinery, "country", "dillen.country") != sender
                || refined != Cents(receipt, "refined_fuel"))
                throw std::runtime_error(tag + " missing actual refinery input");
            const auto after = state.template Field<Object>(sender, stocks, "amounts");
            const auto poolAfter = recipient();
            const auto incomeAfter = ledger();
            if (Read<Integer>(incomeAfter, "day") != day || Read<Integer>(incomeAfter, "count") != count + 1
                || (!Cents(receipt, "supplies") && !Cents(receipt, "fuel")))
                throw std::runtime_error(tag + " no nonzero exile receipt");
            for (const std::string good : {"supplies", "fuel"})
            {
                const auto sent = Cents(receipt, good);
                if (Cents(Read<Object>(receipt, "before_refining"), good) != Cents(before, good)
                    || sent != Cents(before, good) + (good == "fuel" ? refined : 0)
                    || Cents(after, good) || Cents(Read<Object>(receipt, "pool_left"), good)
                    || Cents(poolBefore, good) != Cents(Read<Object>(receipt, "pool_before"), good)
                    || Cents(poolAfter, good) != Cents(Read<Object>(receipt, "pool_after"), good)
                    || Cents(incomeBefore, good) + sent != Cents(incomeAfter, good))
                    throw std::runtime_error(tag + " exile delivery debit, credit or ledger mismatch: " + good);
            }
            apply();
            if (inputs(sender) != posted || recipient() != poolAfter || ledger() != incomeAfter
                || state.template Field<Object>(sender, stocks, "amounts") != after
                || state.template Field<Object>(sender, national, "refinery_receipt") != refinery
                || state.template Field<Integer>(sender, national, "last_production_day") != productionDay
                || state.template Field<Integer>(sender, national, "last_distribution_day") != distributionDay
                || state.template Field<Integer>(state.world, supplyWorld, "last_network_day") != networkDay)
                throw std::runtime_error(tag + " repeated exile delivery or unexpected daily settlement");
            ++positive;
            std::cout << "ASSEMBLY_EXILE_RECEIPT sender=" << tag << " host=" << identity(host) << " seat=" << seat.value
                      << " pool=" << Read<std::string>(receipt, "pool_kind") << " supplies_cents=" << Cents(receipt, "supplies")
                      << " fuel_cents=" << Cents(receipt, "fuel") << " refined_cents=" << refined << std::endl;
        }
        if (!positive) throw std::runtime_error("no nonzero opening exile delivery sample: " + (senderTag.empty() ? "all" : senderTag));
    }
    catch (...)
    {
        restore();
        throw;
    }
    restore();
    std::cout << "ASSEMBLY_EXILE_DELIVERY day=" << day << " tick=" << tick << " positive=" << positive
              << " replay=unchanged restored=yes daily=no" << std::endl;
}

struct Totals
{
    Integer count = 0;
    Integer supplies = 0;
    Integer fuel = 0;
};

template<class Scenario>
void Check(const Scenario& state, bool requireTransfer = false)
{
    const auto day = state.template Field<Integer>(state.world, supplyWorld, "last_network_day");
    if (day < 0 || state.template Field<bool>(state.world, supplyWorld, "warmup_active"))
        throw std::runtime_error("exile ledger requires a settled supply day");
    const auto& entities = state.session.Runtime().Query().Entities();
    const auto& countries = entities.FindByType(kernel::StableEntityTypeId("dillen.country"));
    std::map<Entity, Totals> totals;
    std::size_t transfers = 0, positive = 0, retained = 0, skipped = 0, gaps = 0;
    for (const auto country : countries)
    {
        const auto& inputs = state.template Field<Object>(country, national, "inputs");
        const auto& tag = state.template Field<std::string>(country, "dillen.country.identity", "source_tag");
        if (inputs.get("exile_delivery")) throw std::runtime_error(tag + " unfinished exile delivery");
        if (!inputs.get("exile_handover") || Read<Integer>(Read<Object>(inputs, "exile_handover"), "day") != day)
        {
            if (state.template Field<bool>(country, lifecycle, "government_in_exile")
                && state.template Field<bool>(country, lifecycle, "active") && tag != "REB")
            {
                if (state.template Field<Integer>(country, national, "refinery_ic_day") == day)
                    throw std::runtime_error(tag + " missing daily exile handover");
                ++gaps;
            }
            continue;
        }
        const auto& receipt = Read<Object>(inputs, "exile_handover");
        const auto& status = Read<std::string>(receipt, "status");
        if (Read<std::string>(receipt, "kind") != "daily_handover" || Link(receipt, "sender", "dillen.country") != country
            || state.template Field<Integer>(country, national, "last_distribution_day") == day)
            throw std::runtime_error(tag + " invalid sender or repeated capital distribution");
        if (status == "missing_refinery" || status == "missing_exile_pool" || status == "missing_seat_pool")
        {
            if (receipt.get("host") || receipt.get("pool_after"))
                throw std::runtime_error(tag + " credited unproven exile supply");
            if (status == "missing_seat_pool")
                for (const std::string good : {"supplies", "fuel"})
                    if (Cents(receipt, good) != Cents(Read<Object>(receipt, "pool_left"), good))
                        throw std::runtime_error(tag + " debited unresolved seat: " + good);
            ++gaps;
            continue;
        }
        const auto& refinery = state.template Field<Object>(country, national, "refinery_receipt");
        const auto supplies = Cents(receipt, "supplies");
        const auto fuel = Cents(receipt, "fuel");
        const auto refined = Cents(receipt, "refined_fuel");
        if (Read<Integer>(refinery, "day") != day || Link(refinery, "country", "dillen.country") != country
            || Cents(refinery, "fuel") != refined || refined > fuel)
            throw std::runtime_error(tag + " invalid refinery input for exile handover");
        if (receipt.get("before_refining"))
        {
            const auto& before = Read<Object>(receipt, "before_refining");
            if (Cents(before, "supplies") != supplies || Cents(before, "fuel") + refined != fuel)
                throw std::runtime_error(tag + " did not hand over pre-share stock and new fuel");
        }
        const auto& left = Read<Object>(receipt, "pool_left");
        if (status == "settled")
        {
            const auto seat = CheckCredit(state, country, receipt, tag);
            const auto host = Link(receipt, "host", "dillen.country");
            if (host != state.One(seat, "dillen.country.controls_region", true) || Cents(left, "supplies") || Cents(left, "fuel"))
                throw std::runtime_error(tag + " invalid exile recipient or incomplete debit");
            auto& total = totals[host];
            if (supplies > limit - total.supplies || fuel > limit - total.fuel)
                throw std::runtime_error(tag + " exile ledger overflow");
            total.supplies += supplies;
            total.fuel += fuel;
            ++total.count;
            ++transfers;
            if (supplies || fuel) ++positive;
        }
        else
        {
            const bool absent = status == "no_acting_capital" && state.Related(country, "dillen.country.acting_capital").empty();
            const bool vacant = status == "no_controller"
                && state.Related(state.One(country, "dillen.country.acting_capital"), "dillen.country.controls_region", true).empty();
            if ((!absent && !vacant) || receipt.get("host") || receipt.get("pool_after")
                || Cents(left, "supplies") != supplies || Cents(left, "fuel") != fuel)
                throw std::runtime_error(tag + " invalid skipped exile handover");
            ++skipped;
        }
        if (state.template Field<Integer>(country, national, "last_production_day") != day)
        {
            ++gaps;
            continue;
        }
        const auto& production = state.template Field<Object>(country, national, "production_receipt");
        const auto& held = Read<Object>(production, "exile_pool");
        constexpr Integer cap = 99999900;
        if (Read<Integer>(production, "day") != day || Read<std::string>(held, "handover") != status
            || Cents(production, "fuel") != refined || Cents(held, "fuel") != (std::min)(cap, Cents(left, "fuel"))
            || Cents(held, "supplies") != (std::min)(cap, Cents(left, "supplies") + Cents(production, "supplies")))
            throw std::runtime_error(tag + " today's output did not remain in the private pool");
        if (Cents(production, "supplies")) ++retained;
    }
    for (const auto country : countries)
    {
        const auto& inputs = state.template Field<Object>(country, national, "inputs");
        const auto& ledger = Read<Object>(inputs, "received_from_exiles");
        const auto& expected = totals[country];
        const auto& tag = state.template Field<std::string>(country, "dillen.country.identity", "source_tag");
        if (Read<Integer>(ledger, "day") != day || Read<Integer>(ledger, "count") != expected.count
            || Cents(ledger, "supplies") != expected.supplies || Cents(ledger, "fuel") != expected.fuel)
            throw std::runtime_error(tag + " exile host ledger mismatch");
        const auto& counts = Read<Object>(inputs, "daily_counts");
        if (!expected.count && !counts.get("received_from_exiles_raw")) continue;
        const auto& raw = Read<Object>(counts, "received_from_exiles_raw");
        if (Read<Integer>(counts, "day") != day || Read<Integer>(raw, "supplies") != expected.supplies * 10
            || Read<Integer>(raw, "fuel") != expected.fuel * 10)
            throw std::runtime_error(tag + " exile daily income mismatch");
    }
    std::cout << "ASSEMBLY_EXILE_POOL day=" << day << " transfers=" << transfers << " positive=" << positive
              << " retained=" << retained << " skipped=" << skipped << " gaps=" << gaps << std::endl;
    if (requireTransfer && (!positive || gaps)) throw std::runtime_error("no complete nonzero exile transfer sample");
}

}
