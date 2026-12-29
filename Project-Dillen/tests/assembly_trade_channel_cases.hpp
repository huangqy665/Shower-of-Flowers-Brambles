#pragma once

#include <algorithm>
#include <cstdint>
#include <exception>
#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "assembly_diplomacy_acceptance.hpp"
#include "authoritative_world.hpp"

namespace dillen::tests::assembly_trade_channel {

using assembly_diplomacy::Countries;
using assembly_diplomacy::Entity;
using assembly_diplomacy::Require;
using assembly_diplomacy::Save;
using assembly_diplomacy::Scenario;
using assembly_diplomacy::Value;
using Integer = std::int64_t;
using Object = Value::Object;

inline Integer Number(const Value& value) { return std::get<Integer>(value.data); }
inline const Object& Fields(const Value& value) { return std::get<Object>(value.data); }

struct Cases
{
    const Scenario& state;
    const Entity germany = state.countries.at("GER");
    const Entity china = state.countries.at("CHI");
    const Entity player = state.countries.at("SOV");
    const Integer origin = Number(state.Field(state.world, "dillen.world.clock", "origin_units"));
    static constexpr auto window = "dillen.diplomacy.dispatch_window";
    static constexpr auto offer = "dillen.diplomacy.offer_state";
    static constexpr auto payload = "dillen.diplomacy.trade_payload";
    static constexpr auto terms = "dillen.diplomacy.trade_terms";
    static constexpr auto rows = "dillen.diplomacy.economic::rows";
    static constexpr auto begin = "dillen.diplomacy.economic::begin_trade";
    static constexpr auto respond = "dillen.diplomacy.economic::respond_trade";
    static constexpr auto post = "dillen.diplomacy.economic::post_land_cash_day";

    Entity Channel(Entity sender, Entity recipient) const
    {
        const auto type = kernel::StableEntityTypeId("dillen.diplomacy.dispatch_pair");
        const Value from(state.Reference(sender)), to(state.Reference(recipient));
        Entity result{};
        for (const auto& [entity, record] : state.engine.Query().Entities().All())
        {
            if (record.type != type || state.PendingDirection(entity) || state.Field(entity, window, "sender") != from
                || state.Field(entity, window, "receiver") != to) continue;
            Require(!result.value, "duplicate dispatch direction");
            result = entity;
        }
        return result;
    }

    double Balance(Entity sender, const char* recipient) const
    {
        const auto& balances = Fields(state.Field(sender, "dillen.country.ai", "relations_milli"));
        Require(balances.count(recipient) == 1, std::string("missing opening relation to ") + recipient);
        const auto raw = Number(balances.at(recipient));
        Require(raw >= -200000 && raw <= 200000, "invalid relation projection");
        return static_cast<double>(raw) / 1000.0;
    }

    void CheckChannel(Entity channel, double points, Integer until) const
    {
        Require(channel.value != 0, "missing directed trade channel");
        const auto& standing = Fields(state.Field(channel, window, "standing"));
        Require(standing.at("value") == Value(points) && !standing.count("history_value")
            && Number(state.Field(channel, window, "verified_units")) == -1
            && Number(state.Field(channel, window, "enroute_until")) == until,
            "wrong trade standing, fabricated verification or incorrect dispatch clock");
    }

    Entity Submit(Entity sender, Entity recipient, bool buying, Integer amount, bool expected) const
    {
        auto arguments = state.Arguments(sender, {recipient, state.world});
        const auto steps = (amount + 50) / 100;
        arguments.inputs = {{"good", Value("metal")}, {"side", Value(buying ? "to_milli" : "from_milli")},
            {"place", Value(buying ? 500 + steps : 500 - steps)}, {"amount_milli", Value(amount)}};
        const auto revision = state.engine.Query().Revision();
        const auto sequence = state.Field(state.world, "dillen.world.instance_sequence", "next");
        const auto missing = expected ? (!Channel(sender, recipient).value + !Channel(recipient, sender).value) : 0;
        const auto influence = state.Influence(sender);
        const auto result = state.engine.ApplyContextProgram(kernel::StableContextProgramId("dillen.ai.lua.foreign::submit_trade"),
            std::nullopt, arguments, state.engine.Query().Tick(), state.commandPolicy);
        const auto detail = " status=" + std::to_string(static_cast<int>(result.status))
            + " " + result.precondition.message + " " + result.effects.message;
        if (!expected)
        {
            Require(result.status == runtime::SemanticTransactionStatus::PreconditionRejected
                && result.precondition.outcome == kernel::AlgorithmSemanticPredicateOutcome::NoMatch
                && state.engine.Query().Revision() == revision && state.Influence(sender) == influence
                && state.Field(state.world, "dillen.world.instance_sequence", "next") == sequence,
                "rejected AI order wrote state or failed outside eligibility" + detail);
            return {};
        }
        Require(result && result.commit && state.engine.Query().Revision() > revision, "AI trade submission" + detail);
        Require(Number(state.Field(state.world, "dillen.world.instance_sequence", "next")) == Number(sequence) + missing + 1,
            "expected only the selected pair's missing windows and one offer");
        const auto ticket = state.Receipt(sender, recipient, "trade", "pending");
        Require(state.Influence(sender) == influence - 3.0 && state.Field(ticket, offer, "influence_paid") == Value(3.0)
            && state.Field(ticket, payload, "quoted_relation") == state.Standing(recipient, sender).at("value")
            && Number(state.Field(ticket, offer, "created_units")) == origin
            && Fields(state.Field(ticket, payload, buying ? "trade_to" : "trade_from")).at("metal")
                == Value(static_cast<double>(amount) / 1000.0), "wrong fee, quote direction or selected quantity");
        return ticket;
    }

    void Cold() const
    {
        Require(!Channel(germany, china).value && !Channel(china, germany).value, "unsolicited GER/CHI materialization");
    }

    std::vector<Value> ReviewOrder(const char* field, Entity excluded = {}) const
    {
        const auto* stream = state.engine.RngSnapshot().Find(kernel::StableRngStreamId("dillen.ai.ministers"));
        Require(stream && stream->drawCount == 5 * state.countries.size(), "wrong minister RNG consumption");
        std::map<Integer, Entity> registry;
        for (const auto& [tag, country] : state.countries)
        {
            const auto position = Number(state.Field(country, "dillen.country.identity", "registry_position"));
            Require(position >= 0 && registry.emplace(position, country).second, "invalid registry position: " + tag);
        }
        Require(!registry.empty(), "empty minister registry");
        if (!excluded.value) excluded = registry.begin()->second;
        std::vector<Value> cards;
        for (const auto& [position, country] : registry)
        {
            const auto& card = state.Field(country, "dillen.country.ai", field);
            Require(Fields(card).empty() == (country == excluded), "incorrect minister slot " + std::to_string(position));
            if (country != excluded) cards.push_back(card);
        }
        return cards;
    }

    void BindHistoricalDirections() const
    {
        const auto outward = Channel(china, player), inward = Channel(player, china);
        const auto initial = Number(state.Field(state.world, "dillen.world.instance_sequence", "next"));
        Require(outward.value && inward.value && Balance(china, "SOV") == 0.0
            && state.Standing(player, china).at("history_value") == Value(100.0), "expected asymmetric opening pair");
        state.Apply("dillen.diplomacy.offer::offer_access", china, {player});
        const auto letter = state.Receipt(china, player, "offer_access", "pending");
        CheckChannel(outward, 0.0, origin + 168);
        state.Reply(china, player, letter, "dillen.diplomacy.offer::respond", true);
        CheckChannel(outward, 10.0, origin + 168);
        Require(Number(state.Field(state.world, "dillen.world.instance_sequence", "next")) == initial + 1
            && state.Field(letter, offer, "relation_result") == Value("applied")
            && state.Field(letter, offer, "relation_before") == Value(0.0)
            && state.Field(letter, offer, "relation_after") == Value(10.0)
            && state.Standing(player, china).at("value") == Value(10.0)
            && state.Standing(player, china).at("history_value") == Value(100.0),
            "early access did not settle from the sender's zero balance");

        const auto italy = state.countries.at("ITA"), aligned = Channel(italy, germany);
        const auto balance = Balance(italy, "GER");
        state.Apply("dillen.diplomacy.faction::start_align", italy, {germany, state.Target(germany, "dillen.country.in_faction")});
        auto standing = state.Standing(italy, germany);
        Require(aligned.value && Channel(italy, germany) == aligned && standing.at("value") == Value(balance)
            && !standing.count("history_value") && Number(state.Field(aligned, window, "verified_units")) == origin
            && Number(state.Field(aligned, window, "enroute_until")) == origin + 168, "early alignment lost its direction");
        standing.erase("value");
        kernel::WorldTransaction missing;
        state.TradeField(missing, aligned, window, "standing", Value(std::move(standing)));
        Require(static_cast<bool>(state.engine.ApplyImmediate(missing, state.engine.Query().Tick())), "preverified missing balance");
        const auto sequence = state.Field(state.world, "dillen.world.instance_sequence", "next");
        const auto cards = ReviewOrder("review_card");
        state.Apply("dillen.ai.session::initialize", state.world, {germany});
        Require(ReviewOrder("first_review", germany) == cards, "minister order changed with first player");
        Require(state.Field(state.world, "dillen.world.instance_sequence", "next") == sequence
            && Channel(china, player) == outward && Channel(player, china) == inward && Channel(italy, germany) == aligned
            && Number(state.Field(outward, window, "verified_units")) == origin
            && Number(state.Field(outward, window, "enroute_until")) == origin + 168
            && Number(state.Field(aligned, window, "verified_units")) == origin
            && Number(state.Field(aligned, window, "enroute_until")) == origin + 168
            && state.Standing(italy, germany).count("value") && !state.Standing(italy, germany).count("history_value")
            && state.Standing(player, china).at("history_value") == Value(100.0),
            "binding lost an early dispatch, its balance or the historical direction");
    }

    void BindPendingOffer() const
    {
        const auto nepal = state.countries.at("NEP"), italy = state.countries.at("ITA");
        const auto historical = Channel(germany, italy);
        Require(historical.value && Number(state.Field(historical, window, "verified_units")) == -1,
            "a historical relationship issued a dispatch credential before activation");
        Require(!Channel(nepal, china).value, "NEP/CHI already materialized");
        const auto* request = "dillen.diplomacy.offer::request_access";
        state.Apply(request, nepal, {china});
        const auto pending = state.Receipt(nepal, china, "request_access", "pending");
        const auto channel = Channel(nepal, china);
        const auto sequence = state.Field(state.world, "dillen.world.instance_sequence", "next");
        Require(channel.value && Number(state.Field(channel, window, "verified_units")) == -1
            && Number(state.Field(channel, window, "enroute_until")) == origin + 168, "missing pre-activation dispatch");
        const auto cards = ReviewOrder("review_card");
        state.Apply("dillen.ai.session::initialize", state.world, {china});
        Require(ReviewOrder("first_review", china) == cards, "minister order changed with pending offer");
        Require(state.Field(state.world, "dillen.world.instance_sequence", "next") == sequence
            && Channel(nepal, china) == channel && Channel(germany, italy) == historical
            && Number(state.Field(historical, window, "verified_units")) == origin
            && Number(state.Field(channel, window, "verified_units")) == origin
            && Number(state.Field(channel, window, "enroute_until")) == origin + 168
            && state.Receipt(nepal, china, "request_access", "pending") == pending,
            "activation replaced a direction, offer or dispatch deadline");
        state.Apply(request, nepal, {china}, nullptr, false);
        std::cout << "ASSEMBLY_PENDING_BINDING retained=1 historical=1 allocated=0" << std::endl;
    }

    void Opening() const
    {
        const auto dispatch = kernel::StableEntityTypeId("dillen.diplomacy.dispatch_pair");
        const auto sequence = state.Field(state.world, "dillen.world.instance_sequence", "next");
        constexpr auto session = "dillen.ai.session";
        constexpr auto policy = "dillen.country.ai";
        const auto events = Fields(state.Field(state.world, session, "human_event_pools")).at("SOV");
        const auto decisions = Fields(state.Field(state.world, session, "human_decision_pools")).at("SOV");
        std::size_t reviews = 0;
        for (const auto& entry : state.countries)
        {
            const auto& card = Fields(state.Field(entry.second, policy, "review_card"));
            if (!card.empty()) ++reviews;
        }
        Require(reviews + 1 == state.countries.size(), "wrong prepared minister draw count");
        std::set<std::uint64_t> prepared;
        std::size_t reserved = 0;
        for (const auto& [entity, record] : state.engine.Query().Entities().All())
        {
            if (record.type != dispatch) continue;
            prepared.insert(entity.value);
            if (state.PendingDirection(entity)) ++reserved;
        }
        Require(reserved && reserved <= 2 * state.countries.size(), "missing or excessive opening slots");
        const auto inactive = std::find_if(state.countries.begin(), state.countries.end(), [&](const auto& entry) {
            return state.Field(entry.second, "dillen.country.lifecycle", "active") == Value(false);
        });
        Require(inactive != state.countries.end(), "missing inactive player candidate");
        const auto cards = ReviewOrder("review_card");
        state.Apply("dillen.ai.session::initialize", state.world, {inactive->second}, nullptr, false);
        state.Apply("dillen.ai.session::initialize", state.world, {player});
        Require(ReviewOrder("first_review", player) == cards, "minister order changed after inactive player denial");
        Require(state.Field(state.world, "dillen.world.instance_sequence", "next") == sequence,
            "player binding allocated new entities");
        Require(state.Field(player, policy, "event_pool") == events && state.Field(player, policy, "decision_pool") == decisions
            && Fields(state.Field(state.world, session, "human_event_pools")).empty()
            && Fields(state.Field(state.world, session, "human_decision_pools")).empty()
            && Fields(state.Field(state.world, session, "review_cursor")).empty(), "opening policy pools not consumed");
        for (const auto& [entity, record] : state.engine.Query().Entities().All())
        {
            if (record.type != dispatch) continue;
            Require(prepared.count(entity.value) && !state.PendingDirection(entity)
                && state.Field(entity, window, "sender") != state.Field(entity, window, "receiver"),
                "new, reserved or self direction after player binding");
        }
        for (const auto& [tag, peer] : state.countries)
        {
            Require(Fields(state.Field(peer, policy, "review_card")).empty()
                && Fields(state.Field(peer, policy, "first_review")).empty() == (peer == player),
                "incorrect review assignment: " + tag);
            if (peer == player || state.Field(peer, "dillen.country.lifecycle", "active") != Value(true)) continue;
            for (const auto channel : {Channel(peer, player), Channel(player, peer)})
                Require(channel.value && Number(state.Field(channel, window, "verified_units")) == origin,
                    "missing or unverified opening direction: " + tag);
        }
        std::cout << "ASSEMBLY_OPENING_BINDING countries=" << state.countries.size()
            << " minister_cards=" << reviews << " reserved=" << reserved << " allocated=0" << std::endl;
        const auto poland = state.countries.at("POL");
        kernel::WorldTransaction setup;
        state.PrepareTradeStocks(setup, germany, china);
        state.PrepareTradeStocks(setup, player, poland);
        Require(static_cast<bool>(state.engine.ApplyImmediate(setup, state.engine.Query().Tick())), "trade stock setup");
        Require(state.Field(state.world, "dillen.ai.session", "player") == Value(state.Reference(player))
            && state.Field(germany, "dillen.country.control", "ai") == Value(true)
            && state.Field(china, "dillen.country.control", "ai") == Value(true), "expected SOV player and two AI traders");
        Cold();
        state.Predicate(begin, "trigger", player, {poland}, true);
        Submit(player, poland, true, 1000, false);
        for (const auto sender : {germany, china})
        {
            const auto recipient = sender == germany ? china : germany;
            state.Predicate(rows, "trade_preview", sender, {recipient}, true);
            state.Predicate(rows, "trade_candidate", sender, {recipient}, false);
            state.Apply(begin, sender, {recipient}, nullptr, false);
        }
        Submit(germany, china, false, 50001, false);
        Cold();
    }

    void MissingBalance() const
    {
        auto balances = Fields(state.Field(germany, "dillen.country.ai", "relations_milli"));
        Require(balances.erase("CHI") == 1, "negative case requires an actual GER to CHI projection");
        kernel::WorldTransaction missing;
        state.TradeField(missing, germany, "dillen.country.ai", "relations_milli", Value(std::move(balances)));
        Require(static_cast<bool>(state.engine.ApplyImmediate(missing, state.engine.Query().Tick())), "remove one projection");
        state.Predicate(rows, "trade_preview", china, {germany}, false);
        state.Predicate(rows, "trade_preview", germany, {china}, false);
        Submit(china, germany, true, 1250, false);
        Submit(germany, china, false, 1000, false);
        Cold();
    }

    void AtHour(std::uint64_t hour) const
    {
        const auto tick = static_cast<std::uint64_t>(Number(state.Field(state.world, "dillen.world.clock", "origin_tick"))) + hour;
        Require(state.engine.ApplyImmediate(kernel::WorldTransaction{}, tick) && state.engine.Query().Tick() == tick,
            "failed to advance trade clock to " + std::to_string(hour));
    }

    void Expiry(Entity ticket) const
    {
        AtHour(96);
        state.Predicate(respond, "trigger", germany, {ticket}, true);
        AtHour(97);
        for (const auto* answer : {"accept", "reject"}) state.Apply(respond, germany, {ticket}, answer, false);
        state.Apply("dillen.diplomacy.offer_lifecycle::expire_daily", state.world, {});
        Require(state.Field(ticket, offer, "status") == Value("expired"), "expired trade remained pending");
        AtHour(168);
        Submit(china, germany, true, 1000, false);
        state.Apply(begin, china, {germany}, nullptr, false);
        AtHour(169);
        state.Predicate(rows, "trade_candidate", china, {germany}, true);
        state.Apply(begin, china, {germany});
        const auto draft = state.Receipt(china, germany, "trade", "draft");
        Submit(china, germany, true, 1000, false);
        Require(state.Receipt(china, germany, "trade", "draft") == draft, "AI overwrote live draft");
    }

    Integer Deliver(Entity ticket, bool credit) const
    {
        const auto sender = credit ? germany : china;
        const auto recipient = credit ? china : germany;
        const auto standing = std::get<double>(state.Standing(sender, recipient).at("value").data);
        state.Reply(sender, recipient, ticket, respond, true);
        const auto route = state.Target(ticket, "dillen.diplomacy.economic_route");
        const Value updated((std::min)(200.0, standing + 15.0));
        Require(state.Target(route, "dillen.diplomacy.trade_from") == sender
            && state.Target(route, "dillen.diplomacy.trade_to") == recipient
            && state.Standing(sender, recipient).at("value") == updated
            && state.Standing(recipient, sender).at("value") == updated, "wrong route or acceptance relationship");
        const auto buyerCash = state.TradeMilli(china, "money"), sellerCash = state.TradeMilli(germany, "money");
        const auto bought = state.TradeMilli(china, "metal"), sold = state.TradeMilli(germany, "metal");
        state.Apply(post, sender, {ticket});
        const auto& receipt = Fields(state.Field(route, terms, "delivered"));
        const auto efficiency = Number(receipt.at("efficiency_milli"));
        const auto metal = Number(Fields(receipt.at(credit ? "trade_from" : "trade_to")).at("metal"));
        const auto cash = Number(Fields(receipt.at(credit ? "trade_to" : "trade_from")).at("money_milli"));
        const auto debt = Number(receipt.at("debt_milli"));
        Require(state.Field(route, terms, "last_result") == Value("settled")
            && Fields(state.Field(route, terms, "convoy")).at("owner") == Value(state.Reference(china))
            && metal > 0 && metal == (credit ? 1000 : 1250) * efficiency / 1000
            && state.TradeMilli(china, "metal") == bought + metal && state.TradeMilli(germany, "metal") == sold - metal
            && (credit ? cash == 0 && debt > 0 : cash > 0 && debt == 0)
            && state.TradeMilli(china, "money") == buyerCash - cash
            && state.TradeMilli(germany, "money") == sellerCash + cash + debt, "wrong cash/credit or cargo settlement");
        state.Apply(post, sender, {ticket}, nullptr, false);
        return cash + debt;
    }

    void Run(const char*& stage) const
    {
        Opening();
        const auto cold = state.Checkpoint();
        const auto outward = Balance(germany, "CHI"), inward = Balance(china, "GER");
        stage = "missing projection";
        MissingBalance();
        state.Reload(cold);
        stage = "CHI purchase";
        const auto order = Submit(china, germany, true, 1250, true);
        const auto fromChina = Channel(china, germany), fromGermany = Channel(germany, china);
        CheckChannel(fromChina, inward, origin + 168);
        CheckChannel(fromGermany, outward, -1);
        const auto pending = state.Checkpoint();
        stage = "rejection";
        const auto charged = state.Influence(china);
        state.Reply(china, germany, order, respond, false);
        Require(state.Influence(china) == charged
            && state.engine.Query().Relations().Outgoing(kernel::StableRelationTypeId("dillen.diplomacy.economic_route"), order).empty(),
            "rejection refunded the fee or created a route");
        Submit(china, germany, true, 1250, false);
        state.Predicate(begin, "trigger", germany, {china}, true);
        CheckChannel(fromChina, inward, origin + 168);
        CheckChannel(fromGermany, outward, -1);
        stage = "expiry and in-transit boundaries";
        state.Reload(pending);
        Expiry(order);
        stage = "pending reload and cash settlement";
        state.Reload(pending);
        Require(state.Receipt(china, germany, "trade", "pending") == order && Channel(china, germany) == fromChina
            && Channel(germany, china) == fromGermany, "pending offer or windows changed on reload");
        const auto price = Deliver(order, false);
        stage = "CHI credit permission";
        state.Reload(cold);
        state.Apply("dillen.diplomacy.economic::request_debt", china, {germany});
        const auto request = state.Receipt(china, germany, "request_debt", "pending");
        state.Reply(china, germany, request, "dillen.diplomacy.economic::respond_debt", true);
        state.Pair(china, germany, "dillen.diplomacy.debt_permission", true, false);
        const auto original = Channel(china, germany);
        CheckChannel(original, inward, origin + 168);
        Require(!Channel(germany, china).value, "debt permission fabricated the reverse channel");
        state.Apply(begin, germany, {china}, nullptr, false);
        Submit(china, germany, true, 1250, false);
        stage = "GER sale with existing reverse dispatch";
        const auto sale = Submit(germany, china, false, 1000, true);
        Require(Channel(china, germany) == original, "existing request channel replaced");
        CheckChannel(original, inward, origin + 168);
        CheckChannel(Channel(germany, china), outward, origin + 168);
        state.Reload(state.Checkpoint());
        const auto debt = Deliver(sale, true);
        std::cout << "ASSEMBLY_TRADE_CHANNEL player=SOV CHI_cash_milli=" << price << " GER_credit_milli=" << debt
                  << " no_default=ok rejection=ok expiry=96/97 dispatch=168/169 reload=ok" << std::endl;
    }
};

inline bool Check(host::StandaloneSession& session, const Countries& countries, std::uint64_t worldId,
    const kernel::AlgorithmExecutionPolicy& policy, const kernel::AlgorithmExecutionPolicy& commandPolicy, const Save& opening)
{
    const char* stage = "pending offer before selection";
    try
    {
        world::AuthoritativeWorld branch;
        runtime::KernelRuntime sandbox(branch, session.Runtime().Catalog(), runtime::WorldEventRetention::DispatchOnly);
        const Scenario state{sandbox, policy, countries, Entity{worldId}, commandPolicy};
        state.Reload(opening);
        Cases{state}.BindPendingOffer();
        stage = "historical directions before selection";
        state.Reload(opening);
        Cases{state}.BindHistoricalDirections();
        stage = "SOV opening";
        state.Reload(opening);
        Cases{state}.Run(stage);
        return true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_TRADE_CHANNEL_FAILED " << stage << " " << error.what() << std::endl;
        return false;
    }
}

}
