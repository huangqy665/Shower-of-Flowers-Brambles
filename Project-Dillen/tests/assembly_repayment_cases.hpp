#pragma once

#include <algorithm>
#include <cstdint>
#include <exception>
#include <initializer_list>
#include <iostream>
#include <string>
#include <utility>
#include <variant>

#include "assembly_diplomacy_acceptance.hpp"

namespace dillen::tests::assembly_repayment {

using assembly_diplomacy::Countries;
using assembly_diplomacy::Entity;
using assembly_diplomacy::Require;
using assembly_diplomacy::Save;
using assembly_diplomacy::Scenario;
using assembly_diplomacy::Value;
using Integer = std::int64_t;
using Object = Value::Object;
using Setup = kernel::WorldTransaction;

struct Cases
{
    const Scenario& state;
    const Entity debtor = state.countries.at("CHI");
    const Entity creditor = state.countries.at("GER");
    static constexpr auto stocks = "dillen.country.stockpiles";
    static constexpr auto trade = "dillen.diplomacy.trade_terms";
    static constexpr auto permission = "dillen.diplomacy.debt_permission";
    static constexpr auto post = "dillen.diplomacy.economic::post_land_cash_day";
    static constexpr auto repay = "dillen.diplomacy.settlement::repay_trade_debt";
    static constexpr auto account = "dillen.diplomacy.lend_lease_account";
    static constexpr auto terms = "dillen.diplomacy.lend_lease_terms";
    static constexpr auto giving = "dillen.diplomacy.lend_lease_giver";
    static constexpr auto receiving = "dillen.diplomacy.lend_lease_receiver";

    struct Contract
    {
        Entity issuer;
        Entity order;
        Entity route;
    };

    Object Read(Entity entity, const char* component, const char* field) const
    {
        return std::get<Object>(state.Field(entity, component, field).data);
    }

    Integer Number(Entity entity, const char* component, const char* field) const
    {
        return std::get<Integer>(state.Field(entity, component, field).data);
    }

    void Commit(Setup& setup, std::uint64_t hours = 0) const
    {
        const auto tick = state.engine.Query().Tick() + hours;
        const auto result = state.engine.ApplyImmediate(setup, tick);
        Require(result && state.engine.Query().Tick() == tick,
            "repayment fixture rejected at command " + std::to_string(result.commandIndex));
    }

    void Stock(Entity country, Object amounts, std::uint64_t hours = 0) const
    {
        Setup setup;
        state.TradeField(setup, country, stocks, "amounts", Value(std::move(amounts)));
        Commit(setup, hours);
    }

    Integer Fleet() const
    {
        return Number(debtor, "dillen.country.production", "convoys");
    }

    Contract Sign(bool buyerInitiated) const
    {
        const auto issuer = buyerInitiated ? debtor : creditor;
        const auto other = buyerInitiated ? creditor : debtor;
        state.Apply("dillen.diplomacy.economic::begin_trade", issuer, {other});
        const auto order = state.Receipt(issuer, other, "trade", "draft");
        for (int step = 0; step < 5; ++step)
            state.Apply("dillen.diplomacy.economic::edit_trade", issuer, {order},
                buyerInitiated ? "crude_oil_buy_100" : "crude_oil_sell_100");
        state.Apply("dillen.diplomacy.economic::propose_trade", issuer, {other, order});
        state.Apply("dillen.diplomacy.economic::respond_trade", other, {order}, "accept");
        const auto route = state.Target(order, "dillen.diplomacy.economic_route");
        Require(state.Target(route, "dillen.diplomacy.trade_from") == issuer
            && state.Target(route, "dillen.diplomacy.trade_to") == other
            && state.Field(route, trade, "active") == Value(true), "wrong credit contract endpoints");
        return {issuer, order, route};
    }

    void RejectDelivery(const Contract& contract, Integer debt) const
    {
        const auto buyer = Read(debtor, stocks, "amounts"), seller = Read(creditor, stocks, "amounts");
        const auto reserved = Fleet();
        state.Apply(post, contract.issuer, {contract.order});
        const auto ledger = Read(contract.route, trade, "ledger");
        Require(state.Field(contract.route, trade, "last_result") == Value("insufficient_stock")
            && Read(contract.route, trade, "delivered").empty() && Read(creditor, stocks, "amounts") == seller
            && Read(debtor, stocks, "amounts") == buyer && Fleet() == reserved
            && (debt == 0 ? !ledger.count("debt_milli") : ledger.at("debt_milli") == Value(debt)),
            "unfunded trade leaked goods, money, credit or ships");
        state.Apply(post, contract.issuer, {contract.order}, nullptr, false);
    }

    Integer Deliver(const Contract& contract, Integer available) const
    {
        const auto money = state.TradeMilli(debtor, "money"), proceeds = state.TradeMilli(creditor, "money");
        const auto received = state.TradeMilli(debtor, "crude_oil"), inventory = state.TradeMilli(creditor, "crude_oil");
        state.Apply(post, contract.issuer, {contract.order});
        const auto route = contract.route;
        const auto convoy = Read(route, trade, "convoy");
        const auto ships = std::get<Integer>(convoy.at("ships").data);
        const auto needed = std::get<Integer>(convoy.at("required_ships").data);
        Require(ships > 0 && ships <= needed && Fleet() + ships == available
            && convoy.at("owner") == Value(state.Reference(debtor))
            && std::get<Value::List>(convoy.at("sea_path").data).size() >= 2, "credit trade has no real shipping");
        const auto price = Read(route, trade, contract.issuer == debtor ? "trade_from" : "trade_to");
        const auto efficiency = ships * 1000 / needed;
        const auto credit = std::get<Integer>(price.at("money_milli").data) * efficiency / 1000;
        Require(credit > 0 && state.Field(route, trade, "last_result") == Value("settled")
            && state.TradeMilli(debtor, "money") == money && state.TradeMilli(creditor, "money") == proceeds + credit
            && state.TradeMilli(debtor, "crude_oil") == received + 50 * efficiency
            && state.TradeMilli(creditor, "crude_oil") == inventory - 50 * efficiency
            && Read(route, trade, "delivered").at("debt_milli") == Value(credit)
            && Read(route, trade, "ledger").at("debt_milli") == Value(credit), "incorrect funded delivery");
        state.Apply(post, contract.issuer, {contract.order}, nullptr, false);
        return credit;
    }

    void Cancel(const Contract& contract, Integer available) const
    {
        const auto ledger = Read(contract.route, trade, "ledger");
        const auto influence = state.Influence(debtor);
        const auto prior = std::get<double>(state.Standing(debtor, creditor).at("value").data);
        state.Apply("dillen.diplomacy.economic::cancel_trade", state.countries.at("SOV"),
            {creditor, contract.order}, nullptr, false);
        state.CancelTrade(debtor, creditor, contract.order, contract.route);
        const auto standing = Value((std::max)(-200.0, prior - 15.0));
        Require(Fleet() == available && state.Influence(debtor) == influence
            && state.Standing(debtor, creditor).at("value") == standing
            && state.Standing(creditor, debtor).at("value") == standing
            && Read(contract.route, trade, "ledger") == ledger, "trade cancellation lost ships, standing or debt");
        state.Apply(post, contract.issuer, {contract.order}, nullptr, false);
    }

    void Repay(Entity route, Entity other, Integer day, Integer due) const
    {
        const auto before = state.TradeMilli(debtor, "money"), proceeds = state.TradeMilli(creditor, "money");
        const auto outsider = state.countries.at("SOV");
        const auto unrelated = Read(outsider, stocks, "amounts");
        state.Apply(repay, route, {});
        const auto ledger = Read(route, trade, "ledger");
        Require(ledger.at("last_repayment_day") == Value(day) && ledger.at("daily_repay_milli") == Value(due)
            && (!ledger.count("repaid_milli") ? due == 0 : ledger.at("repaid_milli") == Value(due))
            && state.TradeMilli(debtor, "money") == before - due && state.TradeMilli(creditor, "money") == proceeds + due
            && Read(outsider, stocks, "amounts") == unrelated, "wrong instalment, sign or counterparty");
        for (const auto country : {debtor, creditor})
        {
            const auto amounts = Read(country, stocks, "amounts");
            const auto rest = amounts.count("money_remainder_milli")
                ? std::get<Integer>(amounts.at("money_remainder_milli").data) : 0;
            Require(rest >= 0 && rest < 10, "noncanonical repayment remainder");
        }
        state.Apply(repay, route, {}, nullptr, false);
        state.Apply(repay, other, {}, nullptr, false);
    }

    void Trade(Entity conflict) const
    {
        state.Prepare({"GER"}, "GER", 0.0);
        Setup setup;
        state.PrepareTradeStocks(setup, creditor, debtor);
        Commit(setup);
        const auto available = Fleet();
        state.Apply("dillen.diplomacy.economic::request_debt", debtor, {creditor});
        const auto request = state.Receipt(debtor, creditor, "request_debt", "pending");
        state.Reply(debtor, creditor, request, "dillen.diplomacy.economic::respond_debt", true);
        state.Pair(debtor, creditor, permission, true, false);
        const auto sale = Sign(false);
        state.Apply(repay, sale.route, {}, nullptr, false);
        {
            auto empty = Read(creditor, stocks, "amounts");
            empty.at("crude_oil") = Value(0.0);
            Stock(creditor, empty);
            RejectDelivery(sale, 0);
        }
        const auto restock = [&](std::uint64_t hours) {
            auto goods = Read(creditor, stocks, "amounts");
            goods.at("crude_oil") = Value(50.0);
            Stock(creditor, std::move(goods), hours);
        };
        restock(24);
        const auto first = Deliver(sale, available);
        Cancel(sale, available);
        {
            state.Reload(state.Checkpoint());
            const auto balance = state.TradeMilli(debtor, "money"), proceeds = state.TradeMilli(creditor, "money");
            state.Apply(repay, sale.route, {});
            const auto ledger = Read(sale.route, trade, "ledger");
            Require(ledger.at("daily_repay_milli") == Value(Integer{0}) && ledger.at("debt_milli") == Value(first)
                && state.TradeMilli(debtor, "money") == balance && state.TradeMilli(creditor, "money") == proceeds,
                "war did not suspend collection");
            state.Apply(repay, sale.route, {}, nullptr, false);
        }
        restock(169);
        const auto purchase = Sign(true);
        Require(purchase.route != sale.route, "new order reused a cancelled route");
        const auto second = Deliver(purchase, available);
        const auto day = Number(purchase.route, trade, "last_attempt_day");
        constexpr Integer repaymentDays = 50 * 365;
        const auto due = (first + second) / repaymentDays;
        Require(day > Number(sale.route, trade, "last_attempt_day") && due > (std::max)(first, second) / repaymentDays
            && due < 10, "expected a positive, sub-cent, pooled debt instalment");
        const auto borrowerInfluence = state.Influence(debtor), lenderInfluence = state.Influence(creditor);
        const auto revoke = "dillen.diplomacy.economic::revoke_debt";
        state.Apply(revoke, debtor, {creditor}, nullptr, false);
        state.Apply(revoke, creditor, {debtor});
        state.Pair(debtor, creditor, permission, false, false);
        Require(state.Influence(debtor) == borrowerInfluence - 1.0 && state.Influence(creditor) == lenderInfluence
            && Read(sale.route, trade, "ledger").at("debt_milli") == Value(first)
            && Read(purchase.route, trade, "ledger").at("debt_milli") == Value(second),
            "revocation charged the wrong country or erased outstanding debt");
        state.Apply(revoke, creditor, {debtor}, nullptr, false);
        {
            const auto revoked = state.Checkpoint();
            auto cash = Read(debtor, stocks, "amounts");
            cash.at("money") = Value(0.0);
            cash["money_remainder_milli"] = Value(Integer{0});
            Stock(debtor, std::move(cash));
            restock(24);
            RejectDelivery(purchase, second);
            state.Reload(revoked);
        }
        state.Apply("dillen.war.commands::leave", conflict, {debtor});
        state.Predicate("dillen.diplomacy.war_actions::pair_facts", "at_war", debtor, {state.countries.at("CHC")}, false);
        const auto peaceful = state.Checkpoint();
        {
            auto missing = Read(creditor, stocks, "amounts");
            missing.erase("money");
            Stock(creditor, std::move(missing));
            const auto blocked = state.Checkpoint();
            state.Apply(repay, sale.route, {}, nullptr, false);
            Require(state.Checkpoint() == blocked, "missing creditor inventory changed the world");
        }
        state.Reload(peaceful);
        auto exact = Read(debtor, stocks, "amounts");
        exact.at("money") = Value(0.0);
        exact["money_remainder_milli"] = Value(due);
        Stock(debtor, std::move(exact));
        Repay(purchase.route, sale.route, day, 0);
        state.Reload(peaceful);
        Repay(sale.route, purchase.route, day, due);
        state.Reload(state.Checkpoint());
        state.Apply(repay, purchase.route, {}, nullptr, false);
        const auto balance = state.TradeMilli(debtor, "money");
        Cancel(purchase, available);
        Require(state.TradeMilli(debtor, "money") == balance, "cancellation reversed a completed repayment");
        state.Reload(peaceful);
        Repay(purchase.route, sale.route, day, due);
        std::cout << "ASSEMBLY_REPAYMENT_TRADE first_milli=" << first << " second_milli=" << second
                  << " paid_milli=" << due << " reversed_order=ok" << std::endl;
    }

    Entity Lease(Entity giver, Entity receiver, bool requested) const
    {
        const auto issuer = requested ? receiver : giver;
        const auto other = requested ? giver : receiver;
        const auto kind = requested ? "request_lend_lease" : "offer_lend_lease";
        const auto charge = state.Influence(issuer);
        state.Apply(std::string("dillen.diplomacy.lend_lease::") + kind, issuer, {other});
        const auto gift = state.Receipt(issuer, other, kind, "pending");
        state.Reply(issuer, other, gift, "dillen.diplomacy.lend_lease::respond", true);
        Require(state.Influence(issuer) == charge - (requested ? 1.0 : 0.0)
            && state.Target(gift, giving) == giver && state.Target(gift, receiving) == receiver
            && state.Field(gift, terms, "active") == Value(true) && Number(gift, terms, "weight") == 500
            && Number(gift, terms, "pending_milli") == 0 && Number(gift, terms, "effectiveness_milli") == 0,
            "wrong initial lease, charge or direction");
        return gift;
    }

    void Ended(Entity gift, Entity giver, Entity receiver, const char* key) const
    {
        Require(state.Field(gift, terms, "active") == Value(false) && state.Field(gift, terms, "end_key") == Value(key)
            && Number(gift, terms, "pending_milli") == 0 && Number(gift, terms, "effectiveness_milli") == 0
            && Number(gift, terms, "ended_units") == Number(state.world, "dillen.world.clock", "origin_units") + 1
            && !state.Linked(gift, giving, giver) && !state.Linked(gift, receiving, receiver)
            && state.Field(giver, account, "giving") == Value(Value::List{})
            && Number(giver, account, "max_fraction_milli") == 0, "ended lease retained an entitlement");
    }

    void Leases(Entity conflict) const
    {
        state.Prepare({"JAP", "CDB"}, "JAP", 0.0);
        const auto japan = state.countries.at("JAP"), partner = state.countries.at("CDB");
        const auto receiver = state.countries.at("CHI");
        const auto offered = Lease(japan, receiver, false);
        const auto requested = Lease(partner, receiver, true);
        const auto first = state.Field(offered, terms, "order_key"), second = state.Field(requested, terms, "order_key");
        Require(first != second && state.Field(receiver, account, "receiving") == Value(Value::List{first, second})
            && Number(receiver, account, "income_milli") == 0, "unexpected opening lease receipts");
        const auto agreements = state.Checkpoint();
        const auto distribute = [&](Entity actor, const char* mode, Integer amount, bool expected) {
            auto arguments = state.Arguments(actor, {});
            arguments.inputs.emplace("request", Value(Object{{"id", first}, {"mode", Value(mode)}, {"amount", Value(amount)}}));
            const auto before = state.engine.Query().Revision();
            const auto result = state.engine.ApplyContextProgram(kernel::StableContextProgramId("dillen.diplomacy.lend_lease::distribute"),
                std::nullopt, arguments, state.engine.Query().Tick(), state.commandPolicy);
            Require(expected ? result && state.engine.Query().Revision() > before
                : result.status == runtime::SemanticTransactionStatus::PreconditionRejected
                    && result.precondition.outcome == kernel::AlgorithmSemanticPredicateOutcome::NoMatch
                    && state.engine.Query().Revision() == before,
                std::string("distribution ") + mode + " " + result.precondition.message + " " + result.effects.message);
        };
        distribute(partner, "drag", 37500, false);
        distribute(japan, "drag", 100001, false);
        distribute(japan, "drag", 37500, true);
        distribute(japan, "lock", 0, true);
        distribute(japan, "drag", 25000, false);
        Require(Number(offered, terms, "weight") == 37500 && Number(requested, terms, "weight") == 500,
            "distribution changed the wrong lease or ignored the lock");
        distribute(japan, "lock", 0, true);
        distribute(japan, "drag", 25000, true);
        Require(Number(offered, terms, "weight") == 25000, "distribution did not unlock");
        state.Reload(agreements);
        const auto pending = [&] {
            Setup carry;
            state.TradeField(carry, offered, terms, "pending_milli", Value(Integer{260}));
            state.TradeField(carry, requested, terms, "pending_milli", Value(Integer{480}));
            state.TradeField(carry, receiver, account, "income_milli", Value(Integer{740}));
            Commit(carry, 1);
            state.Apply("dillen.diplomacy.lend_lease::hourly", receiver, {});
        };
        pending();
        Require(Number(offered, terms, "effectiveness_milli") == 1000
            && Number(requested, terms, "effectiveness_milli") == 1000, "land lease did not clear hourly checks");
        const auto live = state.Checkpoint();
        const auto cancel = "dillen.diplomacy.lend_lease::cancel_lend_lease";
        const auto stop = "dillen.diplomacy.lend_lease::stop_lend_lease";
        const auto drain = "dillen.diplomacy.lend_lease::drain_removals";
        state.Apply(cancel, japan, {receiver}, nullptr, false);
        state.Apply(stop, receiver, {japan}, nullptr, false);
        Require(state.Checkpoint() == live, "wrong-direction cancellation changed the world");
        for (const bool byReceiver : {true, false})
        {
            state.Reload(live);
            const auto actor = byReceiver ? receiver : japan;
            const auto peer = byReceiver ? japan : receiver;
            const auto action = byReceiver ? cancel : stop;
            state.Apply(action, actor, {peer});
            Ended(offered, japan, receiver, byReceiver ? "LENDOFFERREFUSED" : "LENDREVOKE");
            Require(Number(receiver, account, "income_milli") == 480
                && state.Field(receiver, account, "receiving") == Value(Value::List{second})
                && state.Field(partner, account, "giving") == Value(Value::List{second})
                && Number(requested, terms, "pending_milli") == 480
                && state.Target(requested, giving) == partner && state.Target(requested, receiving) == receiver,
                "lease cancellation confiscated another giver's income");
            state.Apply(action, actor, {peer}, nullptr, false);
            state.Apply(stop, partner, {receiver});
            Ended(requested, partner, receiver, "LENDREVOKE");
            Require(Number(receiver, account, "income_milli") == 0
                && state.Field(receiver, account, "receiving") == Value(Value::List{}), "orphaned lease balance");
        }
        state.Reload(agreements);
        state.Apply("dillen.war.commands::leave", conflict, {receiver});
        pending();
        Require(Number(offered, terms, "remove_requested_units") >= 0 && Number(requested, terms, "remove_requested_units") >= 0
            && Number(receiver, account, "income_milli") == 740, "ineligible gifts were not queued intact");
        state.Reload(state.Checkpoint());
        state.Apply(drain, receiver, {});
        Ended(offered, japan, receiver, "LENDREVOKE");
        Ended(requested, partner, receiver, "LENDREVOKE");
        Require(Number(receiver, account, "income_milli") == 0
            && state.Field(receiver, account, "receiving") == Value(Value::List{}), "queued removals left unconverted IC");
        state.Apply(drain, receiver, {}, nullptr, false);
    }
};

inline bool Check(host::StandaloneSession& session, const Countries& countries, std::uint64_t worldId,
    const kernel::AlgorithmExecutionPolicy& policy, const kernel::AlgorithmExecutionPolicy& commandPolicy, const Save& opening)
{
    const Scenario state{session.Runtime(), policy, countries, Entity{worldId}, commandPolicy};
    const char* stage = "trade";
    bool passed = false;
    try
    {
        state.Reload(opening);
        const Cases cases{state};
        const auto conflict = state.History();
        cases.Trade(conflict);
        stage = "lend_lease";
        state.Reload(opening);
        cases.Leases(conflict);
        passed = true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_REPAYMENT_FAILED " << stage << " " << error.what() << std::endl;
    }
    try
    {
        state.Reload(opening);
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_REPAYMENT_RESTORE_FAILED " << error.what() << std::endl;
        return false;
    }
    if (passed) std::cout << "ASSEMBLY_REPAYMENT paid=ok revoke=ok cancel=ok lease_carry_fixture=ok restored=yes" << std::endl;
    return passed;
}

}
