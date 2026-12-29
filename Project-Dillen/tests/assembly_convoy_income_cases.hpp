#pragma once

#include <cstdint>
#include <exception>
#include <initializer_list>
#include <iostream>
#include <optional>
#include <string>
#include <utility>
#include <variant>

#include "assembly_diplomacy_acceptance.hpp"
#include "authoritative_world.hpp"

namespace dillen::tests::assembly_convoy_income {

using assembly_diplomacy::Countries;
using assembly_diplomacy::Entity;
using assembly_diplomacy::Require;
using assembly_diplomacy::Save;
using assembly_diplomacy::Scenario;
using assembly_diplomacy::Value;
using Integer = std::int64_t;
using Object = Value::Object;

inline const Object& Fields(const Value& value) { return std::get<Object>(value.data); }
inline Integer Number(const Value& value) { return std::get<Integer>(value.data); }

inline Value Goods(Integer money = 0, Integer oil = 0, Integer metal = 0, Integer energy = 0, Integer rares = 0)
{
    return Value(Object{{"money", Value(money)}, {"crude_oil", Value(oil)}, {"metal", Value(metal)},
        {"energy", Value(energy)}, {"rare_materials", Value(rares)}});
}

struct Cases
{
    const Scenario& state;
    static constexpr auto supply = "dillen.country.supply";
    static constexpr auto convoys = "dillen.country.convoys";
    static constexpr auto terms = "dillen.diplomacy.trade_terms";
    static constexpr auto clock = "dillen.world.clock";
    static constexpr auto post = "dillen.diplomacy.economic::post_land_cash_day";
    const Value home = Goods(17, 91, 233, 508, 37);

    struct Order
    {
        Entity issuer;
        Entity ticket;
        Entity route;
    };

    Integer Calendar(const char* key) const
    {
        const auto& catalog = state.engine.Catalog();
        const auto& calendar = state.Field(state.world, clock, "calendar");
        const kernel::StaticDefinitionId definition{std::get<kernel::MechanismReference>(calendar.data).value};
        const auto slot = catalog.ResolveStaticDefinitionFieldSlot(definition, key);
        const auto* value = slot ? catalog.FindStaticDefinitionValue(definition, *slot) : nullptr;
        Require(value && Number(*value) > 0, std::string("invalid calendar ") + key);
        return Number(*value);
    }

    void Commit(kernel::WorldTransaction& setup, std::uint64_t ticks = 0) const
    {
        const auto target = state.engine.Query().Tick() + ticks;
        const auto result = state.engine.ApplyImmediate(setup, target);
        Require(result && state.engine.Query().Tick() == target,
            "income fixture rejected at command " + std::to_string(result.commandIndex));
    }

    void Prepare(Entity early, Entity late, Integer day) const
    {
        const auto position = [&](Entity country) {
            return Number(state.Field(country, "dillen.country.identity", "registry_position"));
        };
        Require(position(early) >= 0 && position(early) < position(late), "expected countries in declaration order");
        kernel::WorldTransaction setup;
        state.PrepareTradeStocks(setup, early, late);
        for (const auto country : {early, late})
        {
            for (const auto* relation : {"dillen.diplomacy.trade_from", "dillen.diplomacy.trade_to"})
                Require(state.engine.Query().Relations().Incoming(kernel::StableRelationTypeId(relation), country).empty(),
                    "opening trade routes already present");
            Require(std::get<Value::List>(state.Field(country, convoys, "daily_transfers").data).empty(),
                "unexpected opening convoy payments");
            auto inputs = Fields(state.Field(country, supply, "inputs"));
            inputs["convoy_income_raw"] = Value(Object{{"day", Value(day)}, {"home_produced", home}});
            state.TradeField(setup, country, supply, "inputs", Value(std::move(inputs)));
        }
        Commit(setup);
    }

    void Turnover(Entity country, Integer day, std::optional<Value> trade, std::optional<Value> inbound,
        bool currentHome = true) const
    {
        const auto& tag = std::get<std::string>(state.Field(country, "dillen.country.identity", "source_tag").data);
        const auto label = tag + " day=" + std::to_string(day);
        auto expected = Fields(state.Field(country, supply, "inputs"));
        Object account{{"day", Value(day)}};
        if (currentHome) account["home_produced"] = home;
        if (trade) account["traded_for"] = *trade;
        if (inbound) account["convoyed_in"] = *inbound;
        expected["convoy_income_raw"] = Value(std::move(account));
        const auto result = state.engine.ApplyContextProgram(kernel::StableContextProgramId("dillen.supply.income::turnover"),
            std::nullopt, state.Arguments(country, {}), state.engine.Query().Tick(), state.commandPolicy);
        Require(result && result.commit, label + " turnover rejected: " + result.precondition.message + " " + result.effects.message);
        const auto component = kernel::StableComponentTypeId(supply);
        const auto slot = state.engine.Catalog().ResolveComponentFieldSlot(component, 1, "inputs");
        for (const auto& change : result.commit->changes)
        {
            const auto* write = std::get_if<kernel::ComponentFieldChange>(&change);
            Require(write && write->owner == country && write->component == component && slot && write->field == *slot,
                label + " turnover changed more than its own supply inputs");
        }
        const auto& actual = Fields(state.Field(country, supply, "inputs"));
        const auto& receipt = Fields(actual.at("convoy_income_raw"));
        const auto check = [&](const char* key, const std::optional<Value>& amount) {
            const auto part = label + " " + key;
            Require(receipt.count(key) == (amount ? 1u : 0u),
                part + (amount ? " missing" : " published without evidence"));
            if (!amount) return;
            const auto& observed = Fields(receipt.at(key));
            for (const auto& [good, expectedRaw] : Fields(*amount))
            {
                const auto* raw = observed.count(good) ? std::get_if<Integer>(&observed.at(good).data) : nullptr;
                Require(raw && *raw == Number(expectedRaw), part + "." + good + " expected="
                    + std::to_string(Number(expectedRaw)) + " actual=" + (raw ? std::to_string(*raw) : "missing/non-integer"));
            }
        };
        check("traded_for", trade);
        check("convoyed_in", inbound);
        Require(actual == expected, label + " stale date, altered home production or unrelated input change");
    }

    Order Sign(Entity issuer, Entity partner, const char* edit) const
    {
        state.Apply("dillen.diplomacy.economic::begin_trade", issuer, {partner});
        const auto ticket = state.Receipt(issuer, partner, "trade", "draft");
        state.Apply("dillen.diplomacy.economic::edit_trade", issuer, {ticket}, edit);
        state.Apply("dillen.diplomacy.economic::propose_trade", issuer, {partner, ticket});
        state.Reply(issuer, partner, ticket, "dillen.diplomacy.economic::respond_trade", true);
        const auto route = state.Target(ticket, "dillen.diplomacy.economic_route");
        Require(state.Target(route, "dillen.diplomacy.trade_from") == issuer
            && state.Target(route, "dillen.diplomacy.trade_to") == partner
            && state.Field(route, terms, "active") == Value(true)
            && state.Field(route, terms, "last_result") == Value("unattempted")
            && Fields(state.Field(route, terms, "delivered")).empty(), "expected unattempted bilateral route");
        return {issuer, ticket, route};
    }

    Object Settle(const Order& order, Integer day) const
    {
        state.Apply(post, order.issuer, {order.ticket});
        const auto& receipt = Fields(state.Field(order.route, terms, "delivered"));
        Require(state.Field(order.route, terms, "last_result") == Value("settled")
            && Number(state.Field(order.route, terms, "last_attempt_day")) == day && Number(receipt.at("day")) == day,
            "missing dated settlement");
        return receipt;
    }

    Integer Credit(Integer day) const
    {
        const auto seller = state.countries.at("GER"), buyer = state.countries.at("CHI");
        state.Apply("dillen.ai.session::initialize", state.world, {seller});
        Require(state.Standing(seller, buyer).count("value") && state.Standing(buyer, seller).count("value"),
            "German player opening must establish both GER/CHI trade channels");
        Prepare(seller, buyer, day);
        state.Apply("dillen.diplomacy.economic::request_debt", buyer, {seller});
        const auto request = state.Receipt(buyer, seller, "request_debt", "pending");
        state.Reply(buyer, seller, request, "dillen.diplomacy.economic::respond_debt", true);
        state.Pair(buyer, seller, "dillen.diplomacy.debt_permission", true, false);
        const auto order = Sign(seller, buyer, "metal_sell_10");
        const auto before = state.TradeMilli(seller, "money");
        const auto receipt = Settle(order, day);
        const auto debt = Number(receipt.at("debt_milli"));
        const auto metal = Number(Fields(receipt.at("trade_from")).at("metal"));
        Require(debt > 0 && state.TradeMilli(seller, "money") == before + debt
            && Number(Fields(receipt.at("trade_to")).at("money_milli")) == 0
            && metal > 0 && metal == Number(receipt.at("efficiency_milli")), "missing funded wartime credit");
        Turnover(seller, day, Goods(), Goods());
        Turnover(buyer, day, Goods(0, 0, metal), Goods());
        return debt;
    }

    void PostingFixture(Integer day, bool incomplete = false) const
    {
        kernel::WorldTransaction setup;
        for (const auto* tag : {"SOV", "POL"})
        {
            const auto country = state.countries.at(tag);
            const bool inbound = country == state.countries.at("SOV");
            Object raw{{"crude_oil", Value(Integer{1018})}, {"energy", Value(Integer{2049})},
                {"rare_materials", Value(Integer{18})}};
            if (incomplete && inbound) raw.erase("energy");
            const Object posting{{"inbound", Value(inbound)}, {"outbound", Value(!inbound)}, {"milli", Value(raw)}};
            const Object daily{{"money", Value(0.0)}, {"supplies", Value(0.0)}, {"fuel", Value(0.0)}, {"metal", Value(0.0)},
                {"crude_oil", Value(1.01)}, {"energy", Value(2.04)}, {"rare_materials", Value(0.01)}, {"posting", Value(posting)}};
            const Object transfer{{"status", Value("settled")}, {"route_id", Value(Integer{1})}, {"owner", Value("SOV")},
                {"loader", Value("POL")}, {"receiver", Value("SOV")}, {"source_pool_kind", Value("nation")},
                {"destination_pool_kind", Value("local")}, {"last_day", Value(day)}, {"daily", Value(daily)}};
            state.TradeField(setup, country, convoys, "last_day", Value(day));
            state.TradeField(setup, country, convoys, "daily_transfers", Value(Value::List{Value(transfer)}));
        }
        Commit(setup);
    }

    void Run(const char*& stage, const Save& opening) const
    {
        const auto units = Calendar("units_per_day"), step = Calendar("units_per_tick");
        Require(units % step == 0 && Number(state.Field(state.world, clock, "origin_tick"))
            == static_cast<Integer>(state.engine.Query().Tick()), "expected opening clock at origin");
        const auto day = Number(state.Field(state.world, clock, "origin_units")) / units;
        const auto early = state.countries.at("SOV"), late = state.countries.at("POL");
        stage = "empty books";
        state.Apply("dillen.ai.session::initialize", state.world, {early});
        Prepare(early, late, day);
        Turnover(early, day, Goods(), Goods());
        Turnover(late, day, Goods(), Goods());

        stage = "pending early purchase";
        PostingFixture(day);
        const auto cargo = Goods(0, 1018, 0, 2049, 18);
        const auto first = Sign(early, late, "metal_buy_100");
        Turnover(early, day, std::nullopt, cargo);
        Turnover(late, day, std::nullopt, Goods());

        stage = "early purchase";
        const auto purchase = Settle(first, day);
        const auto price = Number(Fields(state.Field(first.route, terms, "trade_from")).at("money_milli"));
        Require(price > 0 && Number(Fields(purchase.at("trade_from")).at("money_milli")) == price
            && Number(Fields(purchase.at("trade_to")).at("metal")) == 10000, "wrong cash purchase receipt");
        const auto metal = Goods(0, 0, 10000);
        Turnover(early, day, metal, cargo);
        Turnover(late, day, Goods(price), Goods());

        stage = "pending later sale";
        const auto second = Sign(late, early, "energy_sell_10");
        Turnover(early, day, metal, cargo);
        Turnover(late, day, std::nullopt, Goods());

        stage = "later sale and cutoff";
        const auto sale = Settle(second, day);
        const auto proceeds = Number(Fields(state.Field(second.route, terms, "trade_to")).at("money_milli"));
        Require(proceeds > 0 && Number(Fields(sale.at("trade_to")).at("money_milli")) == proceeds
            && Number(Fields(sale.at("trade_from")).at("energy")) == 1000, "wrong reverse cash sale receipt");
        const auto money = Goods(price + proceeds);
        Turnover(late, day, money, Goods());
        Turnover(early, day, metal, cargo);

        stage = "same-day cancellation";
        state.CancelTrade(early, late, first.ticket, first.route);
        Require(Fields(state.Field(first.route, terms, "delivered")) == purchase, "cancellation lost the settled receipt");
        Turnover(early, day, metal, cargo);
        Turnover(late, day, money, Goods());
        stage = "idempotence";
        Turnover(early, day, metal, cargo);
        Turnover(late, day, money, Goods());

        stage = "incomplete settled receipt";
        const auto settled = state.Checkpoint();
        auto damaged = sale;
        auto leg = Fields(damaged.at("trade_to"));
        leg.erase("money_milli");
        damaged["trade_to"] = Value(std::move(leg));
        kernel::WorldTransaction damage;
        state.TradeField(damage, second.route, terms, "delivered", Value(std::move(damaged)));
        Commit(damage);
        Turnover(late, day, std::nullopt, Goods());
        Turnover(early, day, metal, cargo);
        stage = "incomplete inbound posting";
        PostingFixture(day, true);
        Turnover(early, day, metal, std::nullopt);
        state.Reload(settled);
        Turnover(early, day, metal, cargo);
        Turnover(late, day, money, Goods());

        stage = "expired daily evidence";
        kernel::WorldTransaction next;
        auto stock = Fields(state.Field(late, "dillen.country.stockpiles", "amounts"));
        stock.at("energy") = Value(0.0);
        state.TradeField(next, late, "dillen.country.stockpiles", "amounts", Value(std::move(stock)));
        Commit(next, static_cast<std::uint64_t>(units / step));
        Turnover(early, day + 1, Goods(), std::nullopt, false);
        Turnover(late, day + 1, std::nullopt, std::nullopt, false);
        stage = "failed exchange";
        state.Apply(post, second.issuer, {second.ticket});
        Require(state.Field(second.route, terms, "last_result") == Value("insufficient_stock")
            && Number(state.Field(second.route, terms, "last_attempt_day")) == day + 1
            && Fields(state.Field(second.route, terms, "delivered")).empty(), "expected dated failure without receipt");
        Turnover(late, day + 1, Goods(), std::nullopt, false);

        stage = "wartime credit";
        state.Reload(opening);
        const auto debt = Credit(day);
        std::cout << "ASSEMBLY_CONVOY_INCOME day=" << day << " SOV_metal=10000 POL_money=" << price << "+" << proceeds
                  << " debt_excluded=" << debt << " cutoff=ok cancelled=ok incomplete=ok idempotent=ok postings=fixture stale=ok"
                  << std::endl;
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
        state.Reload(opening);
        Cases{state}.Run(stage, opening);
        return true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_CONVOY_INCOME_FAILED " << stage << " " << error.what() << std::endl;
        return false;
    }
}

}
