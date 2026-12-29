#pragma once

#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <iostream>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>
#include "declared_session.hpp"
#include "runtime_persistence.hpp"

namespace dillen::tests::assembly_diplomacy {

using Entity = kernel::EntityId;
using Value = kernel::MechanismValue;
using Save = std::vector<std::uint8_t>;
using Countries = std::map<std::string, Entity>;

inline void Require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
}

struct Scenario
{
    runtime::KernelRuntime& engine;
    const kernel::AlgorithmExecutionPolicy& policy;
    const Countries& countries;
    Entity world;
    const kernel::AlgorithmExecutionPolicy& commandPolicy;

    kernel::MechanismReference Reference(Entity entity) const
    {
        const auto* record = engine.Query().Entities().Find(entity);
        Require(record != nullptr, "missing entity " + std::to_string(entity.value));
        return {kernel::MechanismReferenceKind::Entity, record->type.value, entity.value};
    }

    const Value& Field(Entity entity, const char* type, const char* name) const
    {
        const auto component = kernel::StableComponentTypeId(type);
        const auto slot = engine.Catalog().ResolveComponentFieldSlot(component, 1, name);
        const auto* value = slot ? engine.Query().Components().FindField(entity, component, *slot) : nullptr;
        Require(value != nullptr, std::string("missing field ") + type + "." + name);
        return *value;
    }

    bool Linked(Entity source, const char* type, Entity target) const
    {
        const auto& relations = engine.Query().Relations();
        std::size_t count = 0;
        for (const auto edge : relations.Outgoing(kernel::StableRelationTypeId(type), source))
        {
            const auto* record = relations.Find(edge);
            Require(record != nullptr, std::string("missing edge ") + type);
            if (record->target == target) ++count;
        }
        Require(count <= 1, std::string("duplicate edge ") + type);
        return count == 1;
    }

    Entity Target(Entity source, const char* type) const
    {
        const auto& relations = engine.Query().Relations();
        const auto& edges = relations.Outgoing(kernel::StableRelationTypeId(type), source);
        Require(edges.size() == 1 && relations.Find(edges.front()), std::string("expected one target for ") + type);
        return relations.Find(edges.front())->target;
    }

    void Pair(Entity first, Entity second, const char* type, bool forward, bool reverse) const
    {
        Require(Linked(first, type, second) == forward && Linked(second, type, first) == reverse,
            std::string("wrong direction or presence: ") + type + " " + std::to_string(first.value)
                + " -> " + std::to_string(second.value));
    }

    bool PendingDirection(Entity entity) const
    {
        constexpr auto window = "dillen.diplomacy.dispatch_window";
        const auto& standing = std::get<Value::Object>(Field(entity, window, "standing").data);
        const auto held = standing.count("pending_sender") + standing.count("pending_receiver");
        if (!held) return false;
        Require(held == 1 && standing.size() == 1
            && Field(entity, window, "verified_units") == Value(std::int64_t{-1})
            && Field(entity, window, "enroute_until") == Value(std::int64_t{-1})
            && Field(world, "dillen.ai.session", "initialized") == Value(false), "active or ambiguous reserved direction");
        const auto component = kernel::StableComponentTypeId(window);
        for (const auto* name : {"sender", "receiver"})
        {
            const auto slot = engine.Catalog().ResolveComponentFieldSlot(component, 1, name);
            const auto* value = slot ? engine.Query().Components().FindField(entity, component, *slot) : nullptr;
            Require(slot && (!value || std::holds_alternative<std::monostate>(value->data)),
                "reserved dispatch slot already has a party");
        }
        return true;
    }

    Value::Object Standing(Entity sender, Entity receiver) const
    {
        const auto type = kernel::StableEntityTypeId("dillen.diplomacy.dispatch_pair");
        const auto from = Value(Reference(sender));
        const auto to = Value(Reference(receiver));
        const auto* component = "dillen.diplomacy.dispatch_window";
        Value::Object result;
        bool found = false;
        for (const auto& [entity, record] : engine.Query().Entities().All())
        {
            if (record.type != type || PendingDirection(entity) || Field(entity, component, "sender") != from
                || Field(entity, component, "receiver") != to) continue;
            Require(!found, "ambiguous directed standing");
            result = std::get<Value::Object>(Field(entity, component, "standing").data);
            found = true;
        }
        return result;
    }

    runtime::SemanticEffectArguments Arguments(Entity actor, std::initializer_list<Entity> roles) const
    {
        runtime::SemanticEffectArguments arguments;
        arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            Reference(actor).type, actor.value, {}};
        for (const auto role : roles)
            arguments.roles.push_back(std::vector<kernel::MechanismReference>{Reference(role)});
        return arguments;
    }

    void Predicate(const std::string& name, const char* predicate, Entity actor,
        std::initializer_list<Entity> roles, bool expected) const
    {
        const auto program = kernel::StableContextProgramId(name);
        const auto result = engine.QueryContextPredicate(program, kernel::StableContextPredicateId(program, predicate),
            Arguments(actor, roles), policy);
        using Outcome = kernel::AlgorithmSemanticPredicateOutcome;
        Require(result.outcome == (expected ? Outcome::Match : Outcome::NoMatch),
            name + "." + predicate + " unexpected predicate outcome " + std::to_string(static_cast<int>(result.outcome))
                + " " + result.message);
    }

    void Apply(const std::string& name, Entity actor, std::initializer_list<Entity> roles,
        const char* choice = nullptr, bool expected = true) const
    {
        const auto program = kernel::StableContextProgramId(name);
        std::optional<kernel::ContextEntryId> entry;
        if (choice) entry = kernel::StableContextEntryId(program, choice);
        const auto before = engine.Query().Revision();
        const auto result = engine.ApplyContextProgram(program, entry, Arguments(actor, roles), engine.Query().Tick(), commandPolicy);
        if (result.budget.instructionsConsumed > 1000000)
            std::cout << "ASSEMBLY_DIPLOMACY_COMMAND program=" << name << " instructions="
                << result.budget.instructionsConsumed << std::endl;
        const bool passed = expected ? result && engine.Query().Revision() > before
            : result.status == runtime::SemanticTransactionStatus::PreconditionRejected
                && result.precondition.outcome == kernel::AlgorithmSemanticPredicateOutcome::NoMatch
                && engine.Query().Revision() == before;
        Require(passed, name + (choice ? std::string("/") + choice : "") + (expected ? " expected commit" : " expected denial")
            + " status=" + std::to_string(static_cast<int>(result.status)) + " " + result.precondition.message
            + " " + result.effects.message);
    }

    Save Checkpoint() const
    {
        Save saved;
        Require(static_cast<bool>(persistence::RuntimePersistenceService{}.Save(engine, saved)), "diplomacy save");
        return saved;
    }

    void Reload(const Save& saved) const
    {
        Require(static_cast<bool>(persistence::RuntimePersistenceService{}.Load(engine, saved)), "diplomacy load");
        Require(Checkpoint() == saved, "diplomacy save changed across reload");
    }

    Entity History() const
    {
        const auto china = countries.at("CHI"), communists = countries.at("CHC");
        const auto soviets = countries.at("SOV"), germany = countries.at("GER"), italy = countries.at("ITA");
        const auto& relations = engine.Query().Relations();
        Entity conflict{};
        for (const auto edge : relations.Incoming(kernel::StableRelationTypeId("dillen.war.attacker"), china))
        {
            const auto* record = relations.Find(edge);
            Require(record != nullptr, "missing attacker edge");
            if (!Linked(record->source, "dillen.war.defender", communists)) continue;
            Require(!conflict.value && Field(record->source, "dillen.war.state", "key") == Value("Chinesecivilwar"),
                "unexpected parallel Chinese conflict");
            conflict = record->source;
        }
        Require(conflict.value && Linked(conflict, "dillen.war.attacker", countries.at("CDB")), "1936 Chinese civil war sides");
        Predicate("dillen.diplomacy.war_actions::pair_facts", "at_war", china, {communists}, true);
        Predicate("dillen.diplomacy.war_actions::pair_facts", "at_war", communists, {china}, true);
        Pair(china, communists, "dillen.diplomacy.alliance", false, false);
        Pair(china, countries.at("CDB"), "dillen.diplomacy.alliance", true, true);
        Pair(china, countries.at("CJC"), "dillen.diplomacy.military_access", true, false);
        Pair(china, countries.at("CHN"), "dillen.diplomacy.military_access", true, false);
        Pair(soviets, countries.at("MON"), "dillen.diplomacy.alliance", true, true);
        Pair(countries.at("MAN"), countries.at("JAP"), "dillen.diplomacy.overlord", true, false);
        Pair(germany, soviets, "dillen.diplomacy.non_aggression", false, false);
        const auto britain = countries.at("ENG"), belgium = countries.at("BEL");
        Pair(britain, belgium, "dillen.diplomacy.guarantee", true, false);
        Pair(china, communists, "dillen.diplomacy.guarantee", false, false);
        const auto& terms = std::get<Value::Object>(Field(britain, "dillen.diplomacy.guarantee_book", "terms").data);
        const auto& guarantee = std::get<Value::Object>(terms.at("BEL").data);
        Require(guarantee.at("sponsor") == Value(Reference(britain)) && guarantee.at("recipient") == Value(Reference(belgium))
            && guarantee.at("start_units") == Field(world, "dillen.world.clock", "origin_units")
            && guarantee.at("via_faction") == Value(false) && guarantee.count("history"), "historical guarantee terms");
        const auto directed = [&](Entity sender, Entity receiver, double points) {
            const auto standing = Standing(sender, receiver);
            Require(standing.at("value") == Value(points) && standing.at("history_value") == Value(points)
                && standing.at("history_event") == Value("start") && !Standing(receiver, sender).count("history_value"),
                "historical standing must retain its direction");
        };
        directed(germany, italy, 200.0);
        directed(soviets, china, 100.0);
        return conflict;
    }

    void ManifestAccess() const
    {
        const auto actor = countries.at("CHC"), first = countries.at("CJC"), second = countries.at("CHN");
        const auto* access = "dillen.diplomacy.military_access";
        const auto* node = "dillen.force.node";
        const auto link = kernel::StableRelationTypeId(access);
        const auto reinforcements = [&]() {
            Apply("dillen.events::390024", actor, {countries.at("CHI"), actor, world}, "$index:0");
        };
        Pair(actor, first, access, false, false);
        Pair(actor, second, access, false, false);
        reinforcements();
        const auto rules = kernel::StableStaticDefinitionId(kernel::StableStaticDefinitionTypeId("dillen.supply.rules"), "dillen.supply.native");
        const auto slot = engine.Catalog().ResolveStaticDefinitionFieldSlot(rules, "minimum_unit_supplies");
        const auto* minimum = slot ? engine.Catalog().FindStaticDefinitionValue(rules, *slot) : nullptr;
        Require(minimum && *minimum == Value(0.05), "missing minimum unit supply rule");
        Entity manifest{};
        std::size_t regiments = 0;
        const auto& relations = engine.Query().Relations();
        for (const auto edge : relations.Outgoing(kernel::StableRelationTypeId("dillen.country.force_node"), actor))
        {
            const auto part = relations.Find(edge)->target;
            const auto& path = std::get<std::string>(Field(part, node, "key").data);
            if (path.find("chc_14.txt:assembly_node_") == std::string::npos) continue;
            const auto& kind = Field(part, node, "kind");
            if (kind == Value("manifest")) manifest = part;
            if (kind != Value("regiment")) continue;
            const auto& inputs = std::get<Value::Object>(Field(part, "dillen.supply.unit", "inputs").data);
            Require(inputs.at("base_supplies") == *minimum && inputs.at("base_fuel") == Value(0.0)
                && inputs.at("max_strength") == Value(20.0), "event OOB lost supply attributes before first settlement");
            ++regiments;
        }
        Require(manifest.value != 0 && regiments == 6, "390024 did not assemble CHC_14");
        auto values = std::get<Value::Object>(Field(manifest, node, "values").data);
        Require(!values.count("access_applied"), "manifest without access marked as processed");
        values["access_by_tag"] = Value(Value::Object{{"CJC", Value(true)}, {"CHN", Value(false)}});
        kernel::WorldTransaction setup;
        TradeField(setup, manifest, node, "values", Value(std::move(values)));
        setup.commands.push_back(kernel::WorldCommand::AddRelation(link, actor, second));
        Require(static_cast<bool>(engine.ApplyImmediate(setup, engine.Query().Tick())), "pending access manifest");
        Reload(Checkpoint());
        reinforcements();
        Pair(actor, first, access, true, false);
        Pair(actor, second, access, false, false);
        const auto& history = std::get<Value::Object>(Field(actor, "dillen.source.initialization", "history").data);
        const auto& receipts = std::get<Value::Object>(history.at("military_access").data);
        for (const char* tag : {"CJC", "CHN"})
        {
            const auto& row = std::get<Value::Object>(receipts.at(tag).data);
            Require(row.at("source") == Value(Reference(manifest)) && row.at("holder") == Value(Reference(actor))
                && row.at("grantor") == Value(Reference(countries.at(tag))) && row.at("value") == Value(countries.at(tag) == first),
                "runtime manifest lost access provenance");
        }
        kernel::WorldTransaction revoke;
        const auto& current = engine.Query().Relations();
        for (const auto edge : current.Outgoing(link, actor))
            if (current.Find(edge)->target == first) revoke.commands.push_back(kernel::WorldCommand::RemoveRelation(edge));
        Require(static_cast<bool>(engine.ApplyImmediate(revoke, engine.Query().Tick())), "revoke imported access");
        Reload(Checkpoint());
        reinforcements();
        Pair(actor, first, access, false, false);
        std::cout << "ASSEMBLY_RUNTIME_ACCESS event=390024 manifest=CHC_14 fixture=grant,revoke reload=ok stale=ignored" << std::endl;
    }

    void Prepare(std::initializer_list<const char*> alliancePartners, const char* player = "SOV", double neutrality = 20.0) const
    {
        Apply("dillen.ai.session::initialize", world, {countries.at(player)});
        kernel::WorldTransaction setup;
        const auto adjust = [&](Entity country, const char* type, const char* field, const char* key, double amount) {
            const auto component = kernel::StableComponentTypeId(type);
            const auto slot = engine.Catalog().ResolveComponentFieldSlot(component, 1, field);
            Require(slot.has_value(), std::string("missing setup slot ") + field);
            auto values = std::get<Value::Object>(Field(country, type, field).data);
            values[key] = Value(amount);
            setup.commands.push_back(kernel::WorldCommand::SetComponentField(country, component, *slot, Value(std::move(values))));
        };
        for (const auto* tag : {"GER", "ITA", "CHI", "SOV"})
            adjust(countries.at(tag), "dillen.country.stockpiles", "amounts", "diplo_influence", 20.0);
        for (const auto* tag : alliancePartners)
            adjust(countries.at(tag), "dillen.country.political_values", "values", "neutrality", neutrality);
        Require(static_cast<bool>(engine.ApplyImmediate(setup, engine.Query().Tick())), "diplomacy numeric setup");
    }

    Entity Receipt(Entity sender, Entity recipient, const char* kind, const char* status) const
    {
        const auto& relations = engine.Query().Relations();
        Entity found{};
        for (const auto edge : relations.Incoming(kernel::StableRelationTypeId("dillen.diplomacy.offer_sender"), sender))
        {
            const auto* record = relations.Find(edge);
            Require(record != nullptr, "missing offer sender edge");
            const auto offer = record->source;
            if (!Linked(offer, "dillen.diplomacy.offer_recipient", recipient)
                || Field(offer, "dillen.diplomacy.offer_state", "kind") != Value(kind)
                || Field(offer, "dillen.diplomacy.offer_state", "status") != Value(status)) continue;
            Require(!found.value && relations.Outgoing(kernel::StableRelationTypeId("dillen.diplomacy.offer_sender"), offer).size() == 1
                && relations.Outgoing(kernel::StableRelationTypeId("dillen.diplomacy.offer_recipient"), offer).size() == 1,
                std::string("ambiguous receipt ") + kind);
            found = offer;
        }
        Require(found.value != 0, std::string("missing receipt ") + kind + "/" + status);
        return found;
    }

    double Influence(Entity country) const
    {
        const auto& amounts = std::get<Value::Object>(Field(country, "dillen.country.stockpiles", "amounts").data);
        return std::get<double>(amounts.at("diplo_influence").data);
    }

    Entity Send(Entity sender, Entity recipient, const char* kind, double price) const
    {
        const auto before = Influence(sender);
        const auto command = std::string("dillen.assembly.diplomacy::") + kind;
        Predicate(command, "visible", sender, {recipient}, true);
        Apply(command, sender, {recipient});
        const auto offer = Receipt(sender, recipient, kind, "pending");
        Require(Influence(sender) == before - price
            && Field(offer, "dillen.diplomacy.offer_state", "influence_paid") == Value(price),
            std::string("incorrect proposal cost ") + kind);
        Apply(command, sender, {recipient}, nullptr, false);
        return offer;
    }

    void Reply(Entity sender, Entity recipient, Entity offer, const char* responder, bool accept) const
    {
        Apply(responder, sender, {offer}, "accept", false);
        Predicate(responder, "can_accept", recipient, {offer}, true);
        Apply(responder, recipient, {offer}, accept ? "accept" : "reject");
        Require(Field(offer, "dillen.diplomacy.offer_state", "status") == Value(accept ? "accepted" : "rejected")
            && Field(offer, "dillen.diplomacy.offer_state", "answered_units") == Field(world, "dillen.world.clock", "origin_units"),
            std::string("incorrect reply state ") + responder);
        Apply(responder, recipient, {offer}, "accept", false);
    }

    bool TradeEligible(const char* action, const char* predicate, Entity actor, Entity peer) const
    {
        const auto program = kernel::StableContextProgramId(action);
        const auto result = engine.QueryContextPredicate(program, kernel::StableContextPredicateId(program, predicate),
            Arguments(actor, {peer}), policy);
        using Outcome = kernel::AlgorithmSemanticPredicateOutcome;
        Require(result.outcome == Outcome::Match || result.outcome == Outcome::NoMatch,
            std::string(action) + "." + predicate + " " + result.message);
        return result.outcome == Outcome::Match;
    }

    void TradeField(kernel::WorldTransaction& setup, Entity entity, const char* type, const char* name, Value value) const
    {
        const auto component = kernel::StableComponentTypeId(type);
        const auto slot = engine.Catalog().ResolveComponentFieldSlot(component, 1, name);
        Require(slot.has_value(), std::string("missing trade fixture field ") + type + "." + name);
        setup.commands.push_back(kernel::WorldCommand::SetComponentField(entity, component, *slot, std::move(value)));
    }

    void CheckTradeArea(Entity country) const
    {
        const auto capital = Target(country, "dillen.country.capital_region");
        Require(Field(capital, "dillen.supply.province", "area_known") == Value(true),
            "missing capital trade area at session start");
    }

    void PrepareTradeStocks(kernel::WorldTransaction& setup, Entity sender, Entity recipient) const
    {
        if (!TradeEligible("dillen.diplomacy.economic::rows", "trade_stocks", sender, recipient))
        {
            for (const auto country : {sender, recipient})
            {
                const auto capital = Target(country, "dillen.country.capital_region");
                const auto& stock = std::get<Value::Object>(Field(country, "dillen.country.stockpiles", "amounts").data);
                const auto& records = std::get<Value::Object>(Field(country, "dillen.country.resource_initialization", "records").data);
                std::cerr << "ASSEMBLY_DIPLOMACY_TRADE stock_sources="
                    << std::get<std::string>(Field(country, "dillen.country.identity", "source_tag").data)
                    << " capital_alias=" << (Field(capital, "dillen.supply.province", "capital_alias") == Value(true));
                for (const auto* good : {"money", "energy", "metal", "rare_materials", "crude_oil", "fuel", "supplies"})
                {
                    std::cerr << ' ' << good << '=' << stock.count(good) << ':';
                    if (!records.count(good)) continue;
                    const auto& record = std::get<Value::Object>(records.at(good).data);
                    if (record.count("status")) std::cerr << std::get<std::string>(record.at("status").data);
                }
                std::cerr << std::endl;
            }
            throw std::runtime_error("opening trade_stocks missing capital alias or resource provenance");
        }
        for (const auto country : {sender, recipient})
        {
            const auto* type = "dillen.country.stockpiles";
            auto amounts = std::get<Value::Object>(Field(country, type, "amounts").data);
            for (const auto* key : {"money", "energy", "metal", "diplo_influence"}) amounts[key] = Value(20.0);
            TradeField(setup, country, type, "amounts", Value(std::move(amounts)));
        }
    }

    std::int64_t TradeMilli(Entity country, const char* good) const
    {
        const auto& pool = std::get<Value::Object>(Field(country, "dillen.country.stockpiles", "amounts").data);
        const auto amount = static_cast<std::int64_t>(std::get<double>(pool.at(good).data) * 1000.0 + 0.5);
        if (std::string(good) == "money")
            return amount + (pool.count("money_remainder_milli") ? std::get<std::int64_t>(pool.at("money_remainder_milli").data) : 0);
        if (!pool.count("trade_remainders_milli")) return amount;
        const auto& rest = std::get<Value::Object>(pool.at("trade_remainders_milli").data);
        return amount + (rest.count(good) ? std::get<std::int64_t>(rest.at(good).data) : 0);
    }

    void CancelTrade(Entity actor, Entity peer, Entity order, Entity route) const
    {
        const auto* cancel = "dillen.diplomacy.economic::cancel_trade";
        const auto* terms = "dillen.diplomacy.trade_terms";
        Apply(cancel, actor, {peer, order});
        Require(Field(route, terms, "active") == Value(false) && Field(route, terms, "last_result") == Value("cancelled")
            && std::get<Value::Object>(Field(route, terms, "convoy").data).empty(), "cancelled route retained transport");
        Apply(cancel, actor, {peer, order}, nullptr, false);
    }

    void AutomatedTrade(Entity buyer, Entity seller) const
    {
        const auto initial = Checkpoint();
        const auto* automate = "dillen.diplomacy.economic::automated_trades";
        const auto* state = "dillen.diplomacy.offer_state";
        Apply("dillen.assembly.diplomacy::trade", buyer, {seller});
        const auto order = Receipt(buyer, seller, "trade", "draft");
        Apply("dillen.diplomacy.economic::edit_trade", buyer, {order}, "metal_buy_10");
        Apply("dillen.diplomacy.economic::propose_trade", buyer, {seller, order});
        Apply(automate, seller, {}, nullptr, false);
        Require(Receipt(buyer, seller, "trade", "pending") == order, "manual trade unexpectedly answered");
        auto enable = Arguments(seller, {});
        enable.inputs.emplace("mode", Value(std::int64_t{1}));
        const auto program = kernel::StableContextProgramId("dillen.ai.control::automate_trade");
        const auto changed = engine.ApplyContextProgram(program, std::nullopt, enable, engine.Query().Tick(), commandPolicy);
        Require(changed && Field(seller, "dillen.country.ai", "automate_trade") == Value(true), "enable automatic trade");
        Apply(automate, seller, {});
        const auto& rule = std::get<std::string>(Field(order, state, "ai_rule").data);
        Require(rule == "trade_resource_balance" || rule == "trade_ineligible", "unscored trade: " + rule);
        const auto score = std::get<std::int64_t>(Field(order, state, "ai_score").data);
        const auto roll = std::get<std::int64_t>(Field(order, state, "ai_roll").data);
        const auto* expected = roll < score ? "accepted" : "rejected";
        Require(roll == 47 && Receipt(buyer, seller, "trade", expected) == order, "automated trade receipt or roll");
        Apply("dillen.diplomacy.economic::respond_trade", seller, {order}, "accept", false);
        std::cout << "ASSEMBLY_AUTOMATED_TRADE score=" << score << " roll=" << roll << " receipt=" << expected << std::endl;
        Reload(initial);
    }

    void TradeAtSea(Entity exporter) const
    {
        const auto* rows = "dillen.diplomacy.economic::rows";
        const auto* terms = "dillen.diplomacy.trade_terms";
        const auto* request = "dillen.diplomacy.economic::request_debt";
        const auto* repay = "dillen.diplomacy.settlement::repay_trade_debt";
        const auto* post = "dillen.diplomacy.economic::post_land_cash_day";
        const auto importer = countries.at("CHI");
        const auto fleet = [&] {
            return std::get<std::int64_t>(Field(importer, "dillen.country.production", "convoys").data);
        };
        const auto initial = Checkpoint();
        std::cout << "ASSEMBLY_DIPLOMACY_TRADE case=sea buyer=CHI seller="
            << std::get<std::string>(Field(exporter, "dillen.country.identity", "source_tag").data)
            << " opening_convoys=" << fleet() << std::endl;
        Predicate("dillen.diplomacy.war_actions::pair_facts", "at_war", importer, {countries.at("CHC")}, true);
        Predicate(rows, "opponents", importer, {exporter}, false);
        kernel::WorldTransaction setup;
        CheckTradeArea(importer);
        CheckTradeArea(exporter);
        PrepareTradeStocks(setup, exporter, importer);
        const auto capacity = std::get<double>(Field(importer, "dillen.country.daily", "base_ic").data);
        Require(fleet() > 0 && fleet() == static_cast<std::int64_t>(capacity) / 2, "opening convoy allocation");
        const auto prepared = engine.ApplyImmediate(setup, engine.Query().Tick());
        Require(static_cast<bool>(prepared), "sea trade setup status=" + std::to_string(static_cast<int>(prepared.status))
            + " command=" + std::to_string(prepared.commandIndex));
        Predicate(rows, "cash_corridor", exporter, {importer}, false);
        Predicate(rows, "free_gifts", exporter, {importer}, false);
        for (const auto* predicate : {"trading_relations", "sea_corridor", "sea_lane", "trade_stocks", "request_debt", "debt_terms"})
            Predicate(rows, predicate, importer, {exporter}, true);
        AutomatedTrade(importer, exporter);
        Predicate(request, "trigger", importer, {exporter}, true);
        Apply(request, importer, {exporter});
        const auto permission = Receipt(importer, exporter, "request_debt", "pending");
        Pair(importer, exporter, "dillen.diplomacy.debt_permission", false, false);
        Reply(importer, exporter, permission, "dillen.diplomacy.economic::respond_debt", true);
        Pair(importer, exporter, "dillen.diplomacy.debt_permission", true, false);
        const auto available = fleet();
        Predicate("dillen.diplomacy.economic::begin_trade", "trigger", exporter, {importer}, true);
        Apply("dillen.assembly.diplomacy::trade", exporter, {importer});
        const auto order = Receipt(exporter, importer, "trade", "draft");
        Apply("dillen.diplomacy.economic::edit_trade", exporter, {order}, "metal_sell_10");
        Apply("dillen.diplomacy.economic::propose_trade", exporter, {importer, order});
        Reply(exporter, importer, order, "dillen.diplomacy.economic::respond_trade", true);
        const auto route = Target(order, "dillen.diplomacy.economic_route");
        const auto before = TradeMilli(importer, "money"), proceeds = TradeMilli(exporter, "money");
        const auto received = TradeMilli(importer, "metal"), inventory = TradeMilli(exporter, "metal");
        std::cout << "ASSEMBLY_DIPLOMACY_TRADE case=sea route=" << route.value
            << " available=" << available << " reserved=" << available - fleet() << std::endl;
        Apply(post, exporter, {order});
        Reload(Checkpoint());
        const auto& convoy = std::get<Value::Object>(Field(route, terms, "convoy").data);
        const auto& result = std::get<std::string>(Field(route, terms, "last_result").data);
        std::cout << "ASSEMBLY_DIPLOMACY_TRADE case=sea result=" << result << " remaining=" << fleet()
            << " origin=" << convoy.count("origin") << " destination=" << convoy.count("destination")
            << " path=" << (convoy.count("sea_path") ? std::get<Value::List>(convoy.at("sea_path").data).size() : 0)
            << std::endl;
        Require(result == "settled" && convoy.at("mode") == Value("sea") && convoy.count("required_ships"),
            "sea trade did not settle: " + result);
        const auto ships = std::get<std::int64_t>(convoy.at("ships").data);
        const auto needed = std::get<std::int64_t>(convoy.at("required_ships").data);
        const auto origin = Entity{std::get<kernel::MechanismReference>(convoy.at("origin").data).value};
        const auto destination = Entity{std::get<kernel::MechanismReference>(convoy.at("destination").data).value};
        const auto& path = std::get<Value::List>(convoy.at("sea_path").data);
        Require(convoy.at("owner") == Value(Reference(importer)) && ships > 0 && ships <= needed
            && fleet() + ships == available && path.size() >= 2
            && Linked(importer, "dillen.country.controls_region", origin)
            && Linked(exporter, "dillen.country.controls_region", destination)
            && path.front() == Value(Reference(Target(origin, "dillen.map.port_sea")))
            && path.back() == Value(Reference(Target(destination, "dillen.map.port_sea"))),
            "trade carrier, port endpoints or reserved hull count");
        const auto& signedPrice = std::get<Value::Object>(Field(route, terms, "trade_to").data);
        const auto efficiency = ships * 1000 / needed;
        const auto debt = std::get<std::int64_t>(signedPrice.at("money_milli").data) * efficiency / 1000;
        const auto& delivered = std::get<Value::Object>(Field(route, terms, "delivered").data);
        std::cout << "ASSEMBLY_DIPLOMACY_TRADE case=sea ships=" << ships << '/' << needed
            << " efficiency_milli=" << efficiency << " expected_debt=" << debt
            << " credited=" << TradeMilli(exporter, "money") - proceeds << std::endl;
        Require(debt > 0 && TradeMilli(importer, "money") == before && TradeMilli(exporter, "money") == proceeds + debt
            && TradeMilli(importer, "metal") == received + efficiency && TradeMilli(exporter, "metal") == inventory - efficiency
            && delivered.at("efficiency_milli") == Value(efficiency) && delivered.at("debt_milli") == Value(debt)
            && std::get<Value::Object>(delivered.at("trade_from").data).at("metal") == Value(efficiency)
            && std::get<Value::Object>(delivered.at("trade_to").data).at("money_milli") == Value(std::int64_t{0})
            && std::get<Value::Object>(Field(route, terms, "ledger").data).at("debt_milli") == Value(debt),
            "wartime credit must fund exactly the transported amount");
        Apply(post, exporter, {order}, nullptr, false);
        CancelTrade(importer, exporter, order, route);
        Require(fleet() == available, "cancel must return trade ships");
        Apply(repay, route, {});
        Apply(repay, route, {}, nullptr, false);
        Require(TradeMilli(importer, "money") == before && TradeMilli(exporter, "money") == proceeds + debt
            && std::get<Value::Object>(Field(route, terms, "ledger").data).at("debt_milli") == Value(debt),
            "cancel must preserve the debt and war must suspend repayment");
        Reload(initial);
        std::cout << "ASSEMBLY_DIPLOMACY_TRADE case=sea credit=ok cancel=ok restored=yes" << std::endl;
    }

    void TradeGifts() const
    {
        const auto* rows = "dillen.diplomacy.economic::rows";
        const auto* payload = "dillen.diplomacy.trade_payload";
        const auto* terms = "dillen.diplomacy.trade_terms";
        const auto* politics = "dillen.country.political_values";
        const auto* membership = "dillen.country.in_faction";
        const auto* propose = "dillen.diplomacy.economic::propose_trade";
        const auto* post = "dillen.diplomacy.economic::post_land_cash_day";
        const auto giver = countries.at("SOV"), recipient = countries.at("POL");
        const auto initial = Checkpoint();
        std::cout << "ASSEMBLY_DIPLOMACY_TRADE case=gifts giver=SOV recipient=POL" << std::endl;
        const auto camp = Target(giver, membership);
        Require(Field(camp, "dillen.faction.identity", "identifier") == Value("comintern")
            && engine.Query().Relations().Outgoing(kernel::StableRelationTypeId(membership), recipient).empty(),
            "expected Comintern leader and unaffiliated recipient");
        Predicate(rows, "free_gifts", giver, {recipient}, false);
        kernel::WorldTransaction setup;
        PrepareTradeStocks(setup, giver, recipient);
        auto values = std::get<Value::Object>(Field(recipient, politics, "values").data);
        values["neutrality"] = Value(20.0);
        TradeField(setup, recipient, politics, "values", Value(std::move(values)));
        TradeField(setup, recipient, politics, "alignment", Field(giver, politics, "alignment"));
        const auto prepared = engine.ApplyImmediate(setup, engine.Query().Tick());
        Require(static_cast<bool>(prepared), "gift setup status=" + std::to_string(static_cast<int>(prepared.status))
            + " command=" + std::to_string(prepared.commandIndex));
        Predicate(rows, "cash_corridor", giver, {recipient}, true);
        Predicate("dillen.diplomacy.economic::begin_trade", "trigger", giver, {recipient}, true);
        Predicate("dillen.assembly.diplomacy::join_faction", "enabled", recipient, {giver}, true);
        const auto invitation = Send(recipient, giver, "join_faction", 0.0);
        Reply(recipient, giver, invitation, "dillen.diplomacy.faction::respond", true);
        Require(Target(recipient, membership) == camp, "gift recipient not admitted to sender faction");
        for (const auto* predicate : {"free_gifts", "cash_corridor", "trade_stocks"})
            Predicate(rows, predicate, giver, {recipient}, true);
        Predicate("dillen.diplomacy.economic::begin_trade", "trigger", giver, {recipient}, true);
        Apply("dillen.assembly.diplomacy::trade", giver, {recipient});
        const auto draft = Receipt(giver, recipient, "trade", "draft");
        Apply(propose, giver, {recipient, draft}, nullptr, false);
        Apply("dillen.diplomacy.economic::edit_trade", giver, {draft}, "metal_sell_10");
        const auto gift = Checkpoint();
        for (const bool barter : {false, true})
        {
            if (barter)
            {
                Reload(gift);
                Apply("dillen.diplomacy.economic::edit_trade", giver, {draft}, "energy_buy_10");
            }
            const auto quantity = std::int64_t{1000};
            const auto energy = barter ? quantity : std::int64_t{0};
            const auto giverCash = TradeMilli(giver, "money"), recipientCash = TradeMilli(recipient, "money");
            const auto giverMetal = TradeMilli(giver, "metal"), recipientMetal = TradeMilli(recipient, "metal");
            const auto giverEnergy = TradeMilli(giver, "energy"), recipientEnergy = TradeMilli(recipient, "energy");
            std::cout << "ASSEMBLY_DIPLOMACY_TRADE case=" << (barter ? "barter" : "gift")
                << " draft=" << draft.value << std::endl;
            Apply(propose, giver, {recipient, draft});
            for (const auto* side : {"trade_from", "trade_to"})
                Require(std::get<Value::Object>(Field(draft, payload, side).data).at("money") == Value(0.0),
                    "free-resource exchange was charged");
            Reply(giver, recipient, draft, "dillen.diplomacy.economic::respond_trade", true);
            const auto route = Target(draft, "dillen.diplomacy.economic_route");
            Apply(post, giver, {draft});
            const auto& result = std::get<std::string>(Field(route, terms, "last_result").data);
            std::cout << "ASSEMBLY_DIPLOMACY_TRADE route=" << route.value << " result=" << result
                << " metal_milli=" << TradeMilli(recipient, "metal") - recipientMetal
                << " energy_milli=" << TradeMilli(giver, "energy") - giverEnergy << std::endl;
            Require(result == "settled" && std::get<Value::Object>(Field(route, terms, "convoy").data).at("mode") == Value("land"),
                "gift did not settle by land");
            const auto& receipt = std::get<Value::Object>(Field(route, terms, "delivered").data);
            Require(std::get<Value::Object>(receipt.at("trade_from").data).at("metal") == Value(quantity)
                && std::get<Value::Object>(receipt.at("trade_to").data).at("energy") == Value(energy)
                && receipt.at("debt_milli") == Value(std::int64_t{0}), "gift or barter quantities or credit");
            Require(TradeMilli(giver, "money") == giverCash && TradeMilli(recipient, "money") == recipientCash
                && TradeMilli(giver, "metal") == giverMetal - quantity && TradeMilli(recipient, "metal") == recipientMetal + quantity
                && TradeMilli(giver, "energy") == giverEnergy + energy && TradeMilli(recipient, "energy") == recipientEnergy - energy,
                "free trade stock conservation");
            Apply(post, giver, {draft}, nullptr, false);
            Apply("dillen.diplomacy.settlement::repay_trade_debt", route, {}, nullptr, false);
            CancelTrade(giver, recipient, draft, route);
        }
        Reload(initial);
        std::cout << "ASSEMBLY_DIPLOMACY_TRADE gift=ok barter=ok cancel=ok restored=yes" << std::endl;
    }

    void Trade(Entity buyer, Entity seller) const
    {
        const auto* propose = "dillen.diplomacy.economic::propose_trade";
        const auto* cancel = "dillen.diplomacy.economic::cancel_trade";
        const auto* payload = "dillen.diplomacy.trade_payload";
        const auto* terms = "dillen.diplomacy.trade_terms";
        TradeGifts();
        Predicate("dillen.diplomacy.economic::rows", "free_gifts", buyer, {seller}, false);
        const auto before = Influence(buyer);
        for (const auto* predicate : {"trade", "cash_corridor", "land_cash"})
            Predicate("dillen.diplomacy.economic::rows", predicate, buyer, {seller}, true);
        Predicate("dillen.diplomacy.economic::begin_trade", "trigger", buyer, {seller}, true);
        Apply("dillen.assembly.diplomacy::trade", buyer, {seller});
        const auto draft = Receipt(buyer, seller, "trade", "draft");
        Apply(propose, buyer, {seller, draft}, nullptr, false);
        Apply("dillen.diplomacy.economic::edit_trade", buyer, {draft}, "metal_buy_100");
        Apply("dillen.diplomacy.economic::edit_trade", buyer, {draft}, "energy_sell");
        Apply(propose, buyer, {seller, draft}, nullptr, false);
        Apply("dillen.diplomacy.economic::edit_trade", buyer, {draft}, "energy_reset");
        Apply(propose, buyer, {seller, draft});
        Require(Receipt(buyer, seller, "trade", "pending") == draft && Influence(buyer) == before - 3.0
            && Field(draft, "dillen.diplomacy.offer_state", "influence_paid") == Value(3.0), "trade proposal cost");
        Apply(cancel, buyer, {seller, draft}, nullptr, false);
        Reply(buyer, seller, draft, "dillen.diplomacy.economic::respond_trade", true);
        const auto route = Target(draft, "dillen.diplomacy.economic_route");
        Reload(Checkpoint());
        Require(Target(draft, "dillen.diplomacy.economic_route") == route
            && Target(route, "dillen.diplomacy.trade_from") == buyer && Target(route, "dillen.diplomacy.trade_to") == seller
            && Field(route, terms, "active") == Value(true), "accepted trade route");
        Require(Field(route, terms, "trade_from") == Field(draft, payload, "trade_from")
            && Field(route, terms, "trade_to") == Field(draft, payload, "trade_to")
            && std::get<Value::Object>(Field(route, terms, "trade_from").data).at("money") == Value(0.5)
            && std::get<Value::Object>(Field(route, terms, "trade_to").data).at("metal") == Value(10.0),
            "trade cash and metal must match the signed quote");
        const auto balance = [&](Entity country, const char* key) {
            return std::get<double>(std::get<Value::Object>(
                Field(country, "dillen.country.stockpiles", "amounts").data).at(key).data);
        };
        const double cashBefore = balance(buyer, "money"), proceedsBefore = balance(seller, "money");
        const double receivedBefore = balance(buyer, "metal"), inventoryBefore = balance(seller, "metal");
        const auto* deliver = "dillen.diplomacy.economic::post_land_cash_day";
        Apply(deliver, seller, {draft}, nullptr, false);
        Apply(deliver, buyer, {draft});
        Require(Field(route, terms, "last_result") == Value("settled")
            && balance(buyer, "money") == cashBefore - 0.5 && balance(seller, "money") == proceedsBefore + 0.5
            && balance(buyer, "metal") == receivedBefore + 10.0 && balance(seller, "metal") == inventoryBefore - 10.0,
            "land cash settlement did not conserve the signed quantities");
        Apply("dillen.diplomacy.settlement::repay_trade_debt", route, {}, nullptr, false);
        Require(std::get<Value::Object>(Field(route, terms, "convoy").data).at("mode") == Value("land"),
            "land trade reserved shipping");
        Apply(deliver, buyer, {draft}, nullptr, false);
        Apply(cancel, buyer, {seller, draft});
        Require(Field(route, terms, "active") == Value(false) && Field(route, terms, "last_result") == Value("cancelled"),
            "trade cancellation");
        Apply(cancel, buyer, {seller, draft}, nullptr, false);
    }

    void CallAlly(Entity conflict) const
    {
        const auto china = countries.at("CHI"), communists = countries.at("CHC"), soviets = countries.at("SOV");
        const auto* call = "dillen.diplomacy.war_actions::call_ally";
        const auto* respond = "dillen.diplomacy.war_actions::respond_call";
        const auto* facts = "dillen.diplomacy.war_actions::pair_facts";
        const auto* alliance = "dillen.diplomacy.alliance";
        const auto* leave = "dillen.war.commands::leave";
        const auto checkSides = [&](bool joined) {
            Require(Linked(conflict, "dillen.war.attacker", soviets) == joined
                && !Linked(conflict, "dillen.war.defender", soviets), "ally on incorrect war side");
            Predicate(facts, "at_war", soviets, {communists}, joined);
            Predicate(facts, "at_war", communists, {soviets}, joined);
            Predicate(facts, "at_war", china, {communists}, true);
            Predicate(facts, "at_war", china, {soviets}, false);
        };
        checkSides(false);
        Pair(china, soviets, alliance, false, false);
        Apply(call, china, {soviets, conflict, communists, world}, nullptr, false);
        const auto offer = Send(soviets, china, "alliance", 5.0);
        Reply(soviets, china, offer, "dillen.diplomacy.offer::respond", true);
        Pair(china, soviets, alliance, true, true);
        const auto before = Influence(china);
        Apply(call, china, {soviets, conflict, communists, world});
        const auto invitation = Receipt(china, soviets, "call_ally", "pending");
        Require(Influence(china) == before - 1.0
            && Field(invitation, "dillen.diplomacy.war_call", "conflict") == Value(Reference(conflict))
            && Field(invitation, "dillen.diplomacy.war_call", "versus") == Value(Reference(communists)),
            "call must address the current conflict and enemy");
        Apply(call, china, {soviets, conflict, communists, world}, nullptr, false);
        checkSides(false);
        {
            const auto pending = Checkpoint();
            Predicate(respond, "can_reject", soviets, {invitation}, true);
            Reply(china, soviets, invitation, respond, false);
            Pair(china, soviets, alliance, false, false);
            checkSides(false);
            Reload(pending);
        }
        Pair(china, soviets, alliance, true, true);
        Reply(china, soviets, invitation, respond, true);
        checkSides(true);
        Reload(Checkpoint());
        checkSides(true);
        Apply(leave, conflict, {soviets});
        checkSides(false);
        Apply(leave, conflict, {soviets}, nullptr, false);
    }

    void Declaration() const
    {
        const auto actor = countries.at("GER"), target = countries.at("POL");
        const auto* facts = "dillen.diplomacy.war_actions::pair_facts";
        const auto* command = "dillen.assembly.diplomacy::declare_war_conquer";
        Prepare({"GER"}, "GER", 0.0);
        TradeAtSea(actor);
        Predicate(facts, "at_war", actor, {target}, false);
        for (const auto* predicate : {"conquest_allowed", "can_hit", "diplomat", "observation_empty", "can_project"})
            Predicate(facts, predicate, actor, {target}, true);
        Predicate(command, "trigger", actor, {target}, true);
        Apply(command, actor, {target});
        Predicate(facts, "at_war", actor, {target}, true);
        Apply(command, actor, {target}, nullptr, false);
        Reload(Checkpoint());
        Predicate(facts, "at_war", target, {actor}, true);
        Postwar(actor, target);
    }

    void Postwar(Entity attacker, Entity defender) const
    {
        const auto* facts = "dillen.diplomacy.war_actions::pair_facts";
        const auto* truce = "dillen.diplomacy.settlement::truce";
        const auto* capitulate = "dillen.diplomacy.settlement::capitulate";
        const auto* goal = "dillen.diplomacy.settlement::goal";
        const auto* proposal = "dillen.assembly.diplomacy::send_white_peace";
        const auto* response = "dillen.diplomacy.white_peace::respond";
        const auto* receipt = "dillen.diplomacy.white_peace_state";
        const auto* warState = "dillen.war.state";
        Entity conflict{};
        const auto& relations = engine.Query().Relations();
        for (const auto edge : relations.Incoming(kernel::StableRelationTypeId("dillen.war.attacker"), attacker))
        {
            const auto* record = relations.Find(edge);
            Require(record != nullptr, "missing postwar attacker");
            if (!Linked(record->source, "dillen.war.defender", defender)) continue;
            Require(!conflict.value, "ambiguous declaration");
            conflict = record->source;
        }
        Require(conflict.value != 0, "missing declared war");
        const auto attackers = relations.Outgoing(kernel::StableRelationTypeId("dillen.war.attacker"), conflict).size();
        const auto defenders = relations.Outgoing(kernel::StableRelationTypeId("dillen.war.defender"), conflict).size();
        const auto declared = Checkpoint();
        {
            const auto* daily = "dillen.diplomacy.surrender::daily";
            const auto* readings = "dillen.country.daily";
            const auto component = kernel::StableComponentTypeId(readings);
            const auto hour = std::get<std::int64_t>(Field(world, "dillen.world.clock", "origin_units").data);
            const auto setReading = [&](kernel::WorldTransaction& setup, const char* name, Value value) {
                const auto slot = engine.Catalog().ResolveComponentFieldSlot(component, 1, name);
                Require(slot.has_value(), std::string("missing surrender field ") + name);
                setup.commands.push_back(kernel::WorldCommand::SetComponentField(defender, component, *slot, std::move(value)));
            };
            const auto controls = kernel::StableRelationTypeId("dillen.country.controls_region");
            const auto capital = Target(defender, "dillen.country.capital_region");
            kernel::WorldTransaction occupation;
            for (const auto edge : relations.Outgoing(controls, defender))
            {
                const auto* holding = relations.Find(edge);
                Require(holding && relations.Incoming(controls, holding->target).size() == 1, "ambiguous occupation");
                occupation.commands.push_back(kernel::WorldCommand::RemoveRelation(edge));
                occupation.commands.push_back(kernel::WorldCommand::AddRelation(controls, attacker, holding->target));
            }
            setReading(occupation, "surrender_known", Value(true));
            setReading(occupation, "surrender_progress", Value(100.0));
            Require(static_cast<bool>(engine.ApplyImmediate(occupation, engine.Query().Tick()))
                && engine.Query().Relations().Outgoing(controls, defender).empty()
                && Linked(attacker, "dillen.country.controls_region", capital), "surrender occupation setup");
            const auto faction = kernel::StableContextProgramId("dillen.diplomacy.faction::country");
            const auto leadership = engine.QueryContextPredicate(faction, kernel::StableContextPredicateId(faction, "leads"),
                Arguments(attacker, {}), policy);
            using Outcome = kernel::AlgorithmSemanticPredicateOutcome;
            Require(leadership.outcome == Outcome::Match || leadership.outcome == Outcome::NoMatch, "victor leadership");
            std::int64_t expectedScore = 5000 + (leadership.outcome == Outcome::Match ? 2000 : 1000);
            for (const auto edge : engine.Query().Relations().Outgoing(kernel::StableRelationTypeId("dillen.country.owns_region"), defender))
            {
                const auto* province = engine.Query().Relations().Find(edge);
                Require(province != nullptr, "missing surrender province");
                if (!Linked(attacker, "dillen.country.controls_region", province->target)) continue;
                const auto& amounts = std::get<Value::Object>(Field(province->target, "dillen.map.base_values", "amounts").data);
                const auto& levels = std::get<Value::Object>(Field(province->target, "dillen.map.buildings", "levels").data);
                expectedScore += 1000;
                if (amounts.count("points"))
                    expectedScore += static_cast<std::int64_t>(std::get<double>(amounts.at("points").data) * 3000.0);
                if (levels.count("industry"))
                    expectedScore += std::get<std::int64_t>(levels.at("industry").data) * 1000 / 3;
            }
            const auto occupied = Checkpoint();
            const auto checkSurrender = [&] {
                Apply(daily, world, {});
                const auto& result = std::get<Value::Object>(Field(defender, readings, "surrender_case").data);
                Require(result.at("victor") == Value(Reference(attacker)) && result.at("war") == Value(Reference(conflict))
                    && result.at("score") == Value(expectedScore) && result.at("requires_script") == Value(false),
                    "daily surrender selected the wrong victor, war or score");
                Require(Field(defender, readings, "last_surrender_units") == Value(hour), "missing surrender timestamp");
                const auto& values = std::get<Value::Object>(Field(conflict, warState, "values").data);
                const auto& cases = std::get<Value::List>(values.at("capitulations").data);
                Require(cases.size() == 1, "daily surrender did not settle exactly once");
                const auto& entry = std::get<Value::Object>(cases.front().data);
                Require(entry.at("defeated") == Value(Reference(defender)) && entry.at("victor") == Value(Reference(attacker))
                    && entry.at("units") == Value(hour), "capitulation did not match the daily assessment");
                Predicate(facts, "at_war", attacker, {defender}, false);
            };
            checkSurrender();
            Reload(Checkpoint());
            const auto event = kernel::StableContextProgramId("dillen.events::1000141");
            const auto pending = engine.PendingContextCalls();
            const auto surrender = std::find_if(pending.begin(), pending.end(), [&](const auto& call) {
                return call.program == event && call.arguments.subject && call.arguments.subject->id == defender.value;
            });
            Require(surrender != pending.end() && surrender->dueTick == engine.Query().Tick(),
                "conquer did not queue its native surrender event");
            const auto annex = engine.ApplyContextCall(surrender->sequence, kernel::StableContextEntryId(event, "annex"), commandPolicy);
            Require(annex && Linked(attacker, "dillen.country.owns_region", capital)
                && engine.Query().Relations().Outgoing(kernel::StableRelationTypeId("dillen.country.owns_region"), defender).empty(),
                "surrender choice did not transfer title: " + annex.precondition.message + " " + annex.effects.message);
            Reload(Checkpoint());
            Require(Linked(attacker, "dillen.country.owns_region", capital)
                && engine.Query().Relations().Outgoing(kernel::StableRelationTypeId("dillen.country.owns_region"), defender).empty(),
                "annexation did not survive reloading");
            std::cout << "ASSEMBLY_CAPITULATION conquer=1000141 annex=ok reload=ok" << std::endl;
            Reload(occupied);
            constexpr std::int64_t interval = 30 * 24;
            const auto previousSurrender = [&](std::int64_t elapsed) {
                kernel::WorldTransaction setup;
                setReading(setup, "last_surrender_units", Value(hour - elapsed));
                Require(static_cast<bool>(engine.ApplyImmediate(setup, engine.Query().Tick())), "surrender interval setup");
            };
            previousSurrender(interval - 1);
            const auto blocked = engine.ApplyContextProgram(kernel::StableContextProgramId(daily), std::nullopt,
                Arguments(world, {}), engine.Query().Tick(), commandPolicy);
            Require(blocked && Field(defender, readings, "last_surrender_units") == Value(hour - interval + 1)
                && std::get<Value::Object>(Field(defender, readings, "surrender_case").data).empty(),
                "daily surrender ignored the 30-day gate");
            Predicate(facts, "at_war", attacker, {defender}, true);
            previousSurrender(interval);
            checkSurrender();
        }
        Reload(declared);
        {
            const auto* daily = "dillen.diplomacy.surrender::daily";
            const auto* readings = "dillen.country.daily";
            const auto* lifecycle = "dillen.country.lifecycle";
            const auto* title = "dillen.country.owns_region";
            const auto* control = "dillen.country.controls_region";
            const auto* seat = "dillen.country.capital_region";
            const auto* camp = "dillen.country.in_faction";
            const auto* civil = "dillen.diplomacy.settlement::civil_war";
            const auto germany = countries.at("GER"), france = countries.at("FRA"), britain = countries.at("ENG");
            const auto soviets = countries.at("SOV"), vichy = countries.at("VIC"), italy = countries.at("ITA");
            const auto allies = Target(britain, camp);
            const auto now = Field(world, "dillen.world.clock", "origin_units");
            const auto commit = [&](kernel::WorldTransaction& setup, const std::string& label) {
                const auto result = engine.ApplyImmediate(setup, engine.Query().Tick());
                Require(static_cast<bool>(result), label + " setup status=" + std::to_string(static_cast<int>(result.status))
                    + " command=" + std::to_string(result.commandIndex));
            };
            const auto provinceId = [&](Entity province) {
                return std::get<std::int64_t>(Field(province, "dillen.map.geography", "source_id").data);
            };
            const auto transfer = [&](kernel::WorldTransaction& setup, const char* type, Entity region, Entity from, Entity to) {
                const auto link = kernel::StableRelationTypeId(type);
                const auto& edges = engine.Query().Relations().Incoming(link, region);
                Require(edges.size() == 1 && Linked(from, type, region), std::string("wrong opening ") + type
                    + " province=" + std::to_string(provinceId(region)));
                setup.commands.push_back(kernel::WorldCommand::RemoveRelation(edges.front()));
                setup.commands.push_back(kernel::WorldCommand::AddRelation(link, to, region));
            };
            const auto assertedFlag = [&](Entity nation, const char* key) {
                const auto& flags = std::get<Value::Object>(Field(nation, "dillen.script.flags", "flags").data);
                return flags.count(key) && flags.at(key) == Value(true);
            };
            const auto germanThreat = [&] {
                std::int64_t total = 0;
                for (const auto& [tag, country] : countries)
                {
                    if (tag == "GER" || Field(country, lifecycle, "active") != Value(true)) continue;
                    const auto& felt = std::get<Value::Object>(Field(country, "dillen.diplomacy.economic_threat", "felt_milli").data);
                    if (felt.count("GER")) total += std::get<std::int64_t>(felt.at("GER").data);
                }
                return total;
            };
            const auto settle = [&](const char* cause, Entity claimant, Entity defeated, Entity victor, bool history = false) {
                const std::string label(cause);
                const bool reciprocal = label == "civil_war";
                const auto first = reciprocal ? countries.at("SPR") : claimant;
                const auto second = reciprocal ? countries.at("SPA") : defeated;
                const auto tag = [&](Entity country) { return Field(country, "dillen.country.identity", "source_tag"); };
                std::cout << "ASSEMBLY_CAPITULATION goal=" << label << " claimant=" << std::get<std::string>(tag(claimant).data)
                    << " defeated=" << std::get<std::string>(tag(defeated).data) << " victor=" << std::get<std::string>(tag(victor).data)
                    << " source=" << (history ? "history" : "runtime") << std::endl;
                const auto definition = kernel::StableEntityDefinitionId(kernel::StableEntityTypeId("dillen.war"), "dillen.war.runtime");
                const auto ordinal = std::get<std::int64_t>(Field(world, "dillen.world.instance_sequence", "next").data) + 1;
                const auto war = kernel::StableEntityId(definition, static_cast<std::uint64_t>(ordinal));
                const auto cbType = kernel::StableStaticDefinitionTypeId("dillen.cb_type.definition");
                const auto cb = kernel::StableStaticDefinitionId(cbType, "dillen.cb_type." + label);
                Require(engine.Catalog().FindStaticDefinition(cb) != nullptr, "missing mounted CB " + label);
                const auto claim = [&](Entity actor, Entity receiver) {
                    return Value(Value::Object{{"actor", history ? tag(actor) : Value(Reference(actor))},
                        {"receiver", history ? tag(receiver) : Value(Reference(receiver))}, {"casus_belli", Value(cause)},
                        {"definition", Value(kernel::MakeStaticDefinitionReference(cbType, cb))}, {"added_units", now}});
                };
                Value::List goals{claim(first, second)};
                if (reciprocal) goals.push_back(claim(second, first));
                Value::Object terms{{"attacker_leader", Value(Reference(first))}, {"defender_leader", Value(Reference(second))},
                    {"limited", Value(false)}, {"start_units", now}};
                if (!history) terms["added_goals"] = Value(goals);
                kernel::WorldTransaction setup;
                TradeField(setup, world, "dillen.world.instance_sequence", "next", Value(ordinal));
                setup.commands.push_back(kernel::WorldCommand::InstantiateEntity(definition, static_cast<std::uint64_t>(ordinal)));
                TradeField(setup, war, warState, "values", Value(std::move(terms)));
                if (history) TradeField(setup, war, warState, "history_goals", Value(goals));
                const auto attacking = kernel::StableRelationTypeId("dillen.war.attacker");
                setup.commands.push_back(kernel::WorldCommand::AddRelation(attacking, war, first));
                setup.commands.push_back(kernel::WorldCommand::AddRelation(kernel::StableRelationTypeId("dillen.war.defender"), war, second));
                if (victor != claimant)
                {
                    setup.commands.push_back(kernel::WorldCommand::AddRelation(attacking, war, victor));
                    transfer(setup, control, Target(defeated, seat), defeated, victor);
                }
                TradeField(setup, defeated, readings, "surrender_known", Value(true));
                TradeField(setup, defeated, readings, "surrender_progress", Value(100.0));
                commit(setup, label);
                Predicate(facts, "at_war", claimant, {defeated}, true);
                Predicate(goal, cause, defeated, {victor, war, claimant}, true);
                Predicate(goal, cause, defeated, {victor, war, defeated}, false);
                if (victor != claimant) Predicate(goal, cause, defeated, {victor, war, victor}, false);
                if (reciprocal)
                {
                    Predicate(goal, cause, claimant, {defeated, war, defeated}, true);
                    Predicate(civil, "trigger", defeated, {claimant, war, world}, true);
                    Apply(civil, defeated, {defeated, war, world}, nullptr, false);
                }
                Predicate(capitulate, "requires_script", defeated, {victor, war}, false);
                Predicate(capitulate, "conquer", defeated, {victor, war}, false);
                Predicate(capitulate, "trigger", defeated, {victor, war}, true);
                const auto before = claimant == germany ? germanThreat() : 0;
                Apply(daily, world, {});
                const auto& result = std::get<Value::Object>(Field(defeated, readings, "surrender_case").data);
                Require(result.count("victor") && result.at("victor") == Value(Reference(victor))
                    && result.at("war") == Value(Reference(war)) && result.at("requires_script") == Value(false)
                    && Field(defeated, readings, "last_surrender_units") == now, label + " daily winner or gate mismatch");
                const auto& values = std::get<Value::Object>(Field(war, warState, "values").data);
                Require(values.count("capitulations"), label + " missing daily settlement");
                const auto& cases = std::get<Value::List>(values.at("capitulations").data);
                Require(cases.size() == 1, label + " expected one settlement");
                const auto& entry = std::get<Value::Object>(cases.front().data);
                Require(entry.at(label + "_claimants") == Value(Value::List{Value(Reference(claimant))})
                    && entry.at("conquer_claimants") == Value(Value::List{}), label + " wrong claimant or fallback conquest");
                Require(std::get<Value::List>(Field(war, warState, "history_goals").data).empty()
                    && (!values.count("added_goals") || std::get<Value::List>(values.at("added_goals").data).empty()),
                    label + " retained a surrendered goal");
                if (claimant == germany) Require(germanThreat() > before, label + " failed to spread claimant threat");
                if (!reciprocal) Predicate(facts, "at_war", claimant, {defeated}, label != "restore_france");
            };
            const auto choose = [&](const char* identity, const char* option, Entity actor, Entity recipient) {
                const auto event = kernel::StableContextProgramId(identity);
                const auto calls = engine.PendingContextCalls();
                const auto matches = [&](const auto& call) {
                    return call.program == event && call.arguments.subject && call.arguments.subject->id == recipient.value;
                };
                const auto selected = std::find_if(calls.begin(), calls.end(), matches);
                const std::string label = std::string(identity) + "/" + option;
                if (selected == calls.end())
                {
                    Predicate(identity, "trigger", recipient, {actor, recipient, world}, true);
                    throw std::runtime_error(label + " eligible event missing for recipient, queued="
                        + std::to_string(calls.size()));
                }
                Require(std::count_if(calls.begin(), calls.end(), matches) == 1, label + " duplicated");
                Require(selected->dueTick == engine.Query().Tick(), label + " delayed");
                auto expectedRoles = Arguments(recipient, {actor, recipient, world}).roles;
                expectedRoles.emplace_back(std::nullopt);
                Require(selected->arguments.roles.size() == expectedRoles.size(), label + " role count="
                    + std::to_string(selected->arguments.roles.size()));
                for (std::size_t role = 0; role < expectedRoles.size(); ++role)
                    Require(selected->arguments.roles[role] == expectedRoles[role],
                        label + " wrong role " + std::to_string(role));
                const auto applied = engine.ApplyContextCall(selected->sequence, kernel::StableContextEntryId(event, option), commandPolicy);
                std::cout << "ASSEMBLY_CAPITULATION_CHOICE program=" << label << " instructions="
                    << applied.budget.instructionsConsumed << " line=" << applied.effects.sourceSpan.begin.line << std::endl;
                Require(static_cast<bool>(applied), label + " status=" + std::to_string(static_cast<int>(applied.status))
                    + " " + applied.precondition.message + " " + applied.effects.message);
                for (const auto& call : engine.PendingContextCalls())
                    Require(call.sequence != selected->sequence, label + " choice did not consume its pending call");
            };
            {
                const auto republic = countries.at("SPR"), nationalists = countries.at("SPA"), portugal = countries.at("POR");
                const auto madrid = Target(republic, seat);
                const auto owned = kernel::StableRelationTypeId(title);
                const auto spanishProvince = [&](std::int64_t number) {
                    const auto& graph = engine.Query().Relations();
                    for (const auto edge : graph.Outgoing(owned, republic))
                    {
                        const auto* region = graph.Find(edge);
                        if (region && provinceId(region->target) == number) return region->target;
                    }
                    throw std::runtime_error("missing opening SPR province " + std::to_string(number));
                };
                const auto burgos = spanishProvince(4155), valladolid = spanishProvince(4218);
                kernel::WorldTransaction split;
                for (const auto region : {burgos, valladolid})
                {
                    transfer(split, title, region, republic, nationalists);
                    transfer(split, control, region, republic, region == burgos ? nationalists : portugal);
                    if (!Linked(nationalists, "dillen.country.core_on_region", region))
                        split.commands.push_back(kernel::WorldCommand::AddRelation(
                            kernel::StableRelationTypeId("dillen.country.core_on_region"), nationalists, region));
                }
                const auto capitalType = kernel::StableRelationTypeId(seat);
                for (const auto edge : engine.Query().Relations().Outgoing(capitalType, nationalists))
                    split.commands.push_back(kernel::WorldCommand::RemoveRelation(edge));
                split.commands.push_back(kernel::WorldCommand::AddRelation(capitalType, nationalists, burgos));
                TradeField(split, nationalists, lifecycle, "active", Value(true));
                TradeField(split, nationalists, "dillen.diplomacy.threat_origin", "seat", Value(provinceId(burgos)));
                commit(split, "Spanish civil war");
                const auto partition = Checkpoint();
                const auto civilResult = [&](Entity losing, Entity winning, bool hosted) {
                    const auto& journal = std::get<Value::Object>(Field(losing, readings, "surrender_case").data);
                    Require(journal.count("civil_war_roll") && journal.count("civil_war_hosts")
                        && journal.at("civil_war_claimant") == Value(Reference(winning)), "missing civil war enforcement");
                    const auto draw = std::get<std::int64_t>(journal.at("civil_war_roll").data);
                    const auto hosts = std::get<std::int64_t>(journal.at("civil_war_hosts").data);
                    Require(draw >= 0 && draw < 100 && (hosted ? hosts > 0 : hosts == 0)
                        && Field(losing, lifecycle, "government_in_exile") == Value(hosted)
                        && Field(losing, lifecycle, "active") == Value(hosted), "incorrect exile result: hosts="
                            + std::to_string(hosts) + " roll=" + std::to_string(draw));
                    Predicate(facts, "at_war", losing, {winning}, hosted);
                    Predicate(facts, "at_war", winning, {losing}, hosted);
                };
                settle("civil_war", republic, nationalists, republic);
                civilResult(nationalists, republic, false);
                Require(Linked(republic, title, burgos) && Linked(republic, control, burgos)
                    && Linked(portugal, title, valladolid) && Linked(portugal, control, valladolid)
                    && engine.Query().Relations().Outgoing(owned, nationalists).empty(),
                    "civil annexation ignored the pre-settlement controller");
                Reload(partition);
                kernel::WorldTransaction hosting;
                hosting.commands.push_back(kernel::WorldCommand::AddRelation(kernel::StableRelationTypeId(camp), republic, allies));
                hosting.commands.push_back(kernel::WorldCommand::AddRelation(
                    kernel::StableRelationTypeId("dillen.diplomacy.overlord"), republic, britain));
                commit(hosting, "Spanish exile host");
                settle("civil_war", nationalists, republic, nationalists);
                civilResult(republic, nationalists, true);
                Require(Linked(republic, title, madrid) && Linked(nationalists, control, madrid)
                    && Linked(republic, camp, allies), "exile must transfer control without annexing Madrid");
                std::cout << "ASSEMBLY_CAPITULATION civil_war=annex_and_exile directions=both" << std::endl;
            }
            Reload(declared);
            {
                const auto moscow = Target(soviets, seat);
                settle("barbarossa_war_goal", germany, soviets, germany, true);
                const auto choicePoint = Checkpoint();
                choose("dillen.events::507", "fight_on", germany, soviets);
                Require(assertedFlag(soviets, "su_signs_peace") && assertedFlag(germany, "su_signs_peace")
                    && Linked(soviets, title, moscow) && Target(soviets, seat) == moscow, "507 fight_on did not preserve Moscow");
                Predicate(facts, "at_war", soviets, {germany}, true);
                Reload(choicePoint);
                choose("dillen.events::507", "surrender", germany, soviets);
                Require(assertedFlag(soviets, "su_signs_peace") && Linked(germany, title, moscow)
                    && provinceId(Target(soviets, seat)) == 8594, "507 surrender did not cede Moscow and relocate the capital");
                Predicate(facts, "at_war", soviets, {germany}, false);
                Pair(soviets, germany, "dillen.diplomacy.non_aggression", true, true);
                std::cout << "ASSEMBLY_CAPITULATION barbarossa=507 surrender=ok fight_on=ok" << std::endl;
            }
            Reload(declared);
            {
                const auto paris = Target(france, seat);
                Require(Linked(france, camp, allies) && Field(vichy, lifecycle, "active") == Value(false),
                    "unexpected French opening state");
                settle("vichy_war_goal", germany, france, italy);
                choose("dillen.events::504", "continue_fight", germany, france);
                const auto vichySeat = Target(vichy, seat);
                Require(assertedFlag(france, "fr_signs_peace") && Field(france, lifecycle, "government_in_exile") == Value(true)
                    && Linked(germany, control, paris) && Field(vichy, lifecycle, "active") == Value(true)
                    && provinceId(vichySeat) == 3484 && Linked(vichy, title, vichySeat)
                    && Linked(vichy, "dillen.country.core_on_region", vichySeat), "504 failed to partition France");
                Predicate(facts, "at_war", france, {germany}, true);
                settle("restore_france", britain, vichy, britain);
                Predicate("dillen.events::518", "trigger", vichy, {germany, vichy, world}, false);
                choose("dillen.events::518", "reunite", britain, vichy);
                Require(Field(vichy, lifecycle, "active") == Value(false)
                    && engine.Query().Relations().Outgoing(kernel::StableRelationTypeId(title), vichy).empty()
                    && Linked(france, title, vichySeat) && Linked(germany, control, vichySeat)
                    && !Linked(vichy, "dillen.country.core_on_region", vichySeat), "518 failed to reunite occupied France");
                Predicate(facts, "at_war", france, {germany}, true);
                std::cout << "ASSEMBLY_CAPITULATION vichy=504 restore_france=518 claimant_direction=ok" << std::endl;
            }
            Reload(declared);
        }
        Predicate(capitulate, "filed", defender, {attacker, conflict}, true);
        Predicate(capitulate, "conquer", defender, {attacker, conflict}, true);
        Predicate(goal, "conquer", defender, {attacker, conflict, attacker}, true);
        Predicate(goal, "conquer", defender, {attacker, conflict, defender}, false);
        Predicate(goal, "aquire_all_cores", defender, {attacker, conflict, attacker}, false);
        Predicate(capitulate, "trigger", defender, {attacker, conflict}, false);
        Predicate(truce, "trigger", defender, {attacker}, false);
        Apply(proposal, defender, {attacker, conflict});
        const auto type = kernel::StableEntityTypeId("dillen.diplomacy.white_peace");
        Entity offer{};
        for (const auto& [entity, record] : engine.Query().Entities().All())
        {
            if (record.type != type || Field(entity, receipt, "status") != Value("pending")
                || Field(entity, receipt, "war") != Value(Reference(conflict))) continue;
            Require(!offer.value && Field(entity, receipt, "sender") == Value(Reference(defender))
                && Field(entity, receipt, "receiver") == Value(Reference(attacker)), "misbound peace proposal");
            offer = entity;
        }
        Require(offer.value != 0, "missing pending peace proposal");
        Predicate(facts, "at_war", attacker, {defender}, true);
        Apply(proposal, defender, {attacker, conflict}, nullptr, false);
        Apply(response, defender, {attacker, conflict, offer}, "accept", false);
        const auto pending = Checkpoint();
        Apply(response, attacker, {defender, conflict, offer}, "reject");
        Require(Field(offer, receipt, "status") == Value("rejected"), "peace refusal was not recorded");
        Predicate(facts, "at_war", defender, {attacker}, true);
        Apply(response, attacker, {defender, conflict, offer}, "accept", false);
        Reload(pending);
        Apply("dillen.war.commands::leave", conflict, {defender});
        Require(Field(offer, receipt, "status") == Value("expired"), "departure kept a stale peace proposal");
        Apply(response, attacker, {defender, conflict, offer}, "accept", false);
        Reload(pending);
        Predicate(response, "can_accept", attacker, {defender, conflict, offer}, true);
        Apply(response, attacker, {defender, conflict, offer}, "accept");
        Reload(Checkpoint());
        Require(Field(offer, receipt, "status") == Value("accepted")
            && Field(offer, receipt, "answered_units") == Field(world, "dillen.world.clock", "origin_units")
            && Field(offer, receipt, "expired_units") == Value(std::int64_t{-1}), "peace receipt changed during closure");
        const auto& terms = std::get<Value::Object>(Field(conflict, warState, "values").data);
        Require(terms.at("ended_units") == Field(world, "dillen.world.clock", "origin_units")
            && !terms.count("calls_waiting") && !terms.count("attacker_leader") && !terms.count("defender_leader")
            && std::get<Value::List>(terms.at("added_goals").data).empty(), "stale postwar terms");
        Require(Linked(conflict, "dillen.war.attacker", attacker) == (attackers > 1 && defenders == 1)
            && Linked(conflict, "dillen.war.defender", defender) == (defenders > 1 && attackers == 1),
            "peace did not preserve the unopposed coalition");
        for (const auto& [first, second] : {std::pair{attacker, defender}, std::pair{defender, attacker}})
        {
            Predicate(facts, "at_war", first, {second}, false);
            Predicate(truce, "trigger", first, {second}, true);
        }
        Predicate(capitulate, "bound", defender, {attacker, conflict}, false);
        Apply(response, attacker, {defender, conflict, offer}, "accept", false);
        Reload(declared);
    }

    void Treaties() const
    {
        const auto china = countries.at("CHI"), communists = countries.at("CHC");
        const auto soviets = countries.at("SOV"), germany = countries.at("GER"), italy = countries.at("ITA");
        const auto* alliance = "dillen.diplomacy.alliance";
        const auto* passage = "dillen.diplomacy.military_access";
        const auto* pact = "dillen.diplomacy.non_aggression";
        const auto* membership = "dillen.country.in_faction";
        const auto* ordinary = "dillen.diplomacy.offer::respond";
        const auto* faction = "dillen.diplomacy.faction::respond";
        const auto camp = Target(germany, membership);
        Require(Field(camp, "dillen.faction.identity", "identifier") == Value("axis"), "unexpected opening faction");
        const auto reverse = Standing(italy, germany);
        Require(reverse.count("value") && !reverse.count("history_value")
            && Standing(germany, italy).at("history_value") == Value(200.0), "opposite standing was missing or mirrored");
        const auto unsignedPairs = [&] {
            Pair(soviets, china, passage, false, false);
            Pair(germany, soviets, pact, false, false);
            Pair(germany, italy, alliance, false, false);
            Require(!Linked(italy, membership, camp), "premature faction membership");
        };
        unsignedPairs();
        Apply("dillen.diplomacy.offer::request_access", china, {communists}, nullptr, false);
        Apply("dillen.diplomacy.offer::non_aggression", germany, {countries.at("MAN")}, nullptr, false);
        const auto access = Send(soviets, china, "request_access", 1.0);
        const auto nap = Send(germany, soviets, "non_aggression", 5.0);
        const auto allies = Send(germany, italy, "alliance", 5.0);
        unsignedPairs();
        {
            const auto pending = Checkpoint();
            const auto* inbox = "dillen.diplomacy.offer_ai::inbox";
            const auto* membershipInbox = "dillen.diplomacy.faction::inbox";
            const auto* state = "dillen.diplomacy.offer_state";
            const auto component = kernel::StableComponentTypeId(state);
            const auto number = [&](Entity letter, const char* name) -> std::optional<std::int64_t> {
                const auto slot = engine.Catalog().ResolveComponentFieldSlot(component, 1, name);
                Require(slot.has_value(), std::string("missing AI field ") + name);
                const auto* value = engine.Query().Components().FindField(letter, component, *slot);
                if (!value || std::holds_alternative<std::monostate>(value->data)) return std::nullopt;
                const auto* numberValue = std::get_if<std::int64_t>(&value->data);
                Require(numberValue != nullptr, std::string("noninteger AI field ") + name);
                return *numberValue;
            };
            const auto answered = [&](Entity letter) {
                const auto score = number(letter, "ai_score");
                const auto roll = number(letter, "ai_roll");
                const auto& rule = Field(letter, state, "ai_rule");
                Require(rule != Value("not_scored") && rule != Value("settlement_invalid")
                    && Field(letter, state, "answered_units") == Field(world, "dillen.world.clock", "origin_units"),
                    "AI did not settle valid mail on receipt");
                Require(score || rule == Value("access_neutrality_bound") || rule == Value("nap_distance_bound")
                    || rule == Value("nap_relation_distance_bound"), "unexplained missing AI score");
                if (rule == Value("nap_no_scorer") || rule == Value("access_no_scorer")
                    || rule == Value("faction_score_unavailable"))
                    Require(score == 0, "missing scorer must decline without inventing inputs");
                Require(roll.has_value() == (score && *score > 30) && (!roll || (*roll >= 0 && *roll < 100)),
                    "AI sampled outside the pact answer rule");
                const bool accepted = roll && score && *roll < *score;
                Require(Field(letter, state, "status") == Value(accepted ? "accepted" : "rejected"),
                    "AI settlement differs from score and roll");
                return accepted;
            };
            Predicate(inbox, "trigger", soviets, {}, false);
            Predicate("dillen.diplomacy.offer_ai::special_inbox", "trigger", soviets, {}, false);
            const auto secondNap = Send(soviets, italy, "non_aggression", 5.0);
            Apply(inbox, italy, {});
            Require(!answered(allies) && Field(allies, state, "ai_rule") == Value("alliance_faction")
                && number(allies, "ai_score") == 0, "alliance faction veto");
            Pair(germany, italy, alliance, false, false);
            const bool signedNap = answered(secondNap);
            Pair(soviets, italy, pact, signedNap, signedNap);
            Require(Receipt(germany, soviets, "non_aggression", "pending") == nap, "AI answered player mail");
            Reload(pending);
            Apply(inbox, china, {});
            const bool granted = answered(access);
            const auto accessRoll = number(access, "ai_roll");
            Pair(soviets, china, passage, granted, false);
            Reload(pending);
            Apply(inbox, china, {});
            Require(answered(access) == granted && number(access, "ai_roll") == accessRoll, "access AI replay");
            Reload(pending);
            Reply(soviets, china, access, ordinary, false);
            Reply(germany, soviets, nap, ordinary, false);
            Reply(germany, italy, allies, ordinary, false);
            Require(Influence(soviets) == 20.0 && Influence(germany) == 10.0, "rejection refund");
            const auto declined = Send(italy, germany, "join_faction", 0.0);
            const auto beforeMembership = Checkpoint();
            Apply(membershipInbox, germany, {});
            const bool admitted = answered(declined);
            Require(number(declined, "ai_score").has_value() && Linked(italy, membership, camp) == admitted
                && Linked(declined, "dillen.diplomacy.admitted_country", italy) == admitted, "AI faction settlement");
            Predicate(membershipInbox, "trigger", germany, {}, false);
            Reload(beforeMembership);
            Reply(italy, germany, declined, faction, false);
            unsignedPairs();
            Reload(pending);
        }
        Require(Receipt(soviets, china, "request_access", "pending") == access
            && Receipt(germany, soviets, "non_aggression", "pending") == nap
            && Receipt(germany, italy, "alliance", "pending") == allies, "pending receipt identity after reload");
        Reply(soviets, china, access, ordinary, true);
        Reply(germany, soviets, nap, ordinary, true);
        Reply(germany, italy, allies, ordinary, true);
        const auto signedPairs = [&] {
            Pair(soviets, china, passage, true, false);
            Pair(germany, soviets, pact, true, true);
            Pair(germany, italy, alliance, true, true);
            Require(Standing(soviets, china).at("value") == Value(110.0)
                && Standing(china, soviets).at("value") == Value(110.0), "access standing settlement");
            Predicate("dillen.diplomacy.treaty::signed_nap", "recorded", germany, {soviets}, true);
            Predicate("dillen.diplomacy.treaty::signed_nap", "too_soon", germany, {soviets}, true);
            Require(Receipt(germany, italy, "alliance", "accepted") == allies, "alliance receipt identity");
        };
        signedPairs();
        {
            const auto signedState = Checkpoint();
            Trade(italy, germany);
            Reload(signedState);
            Apply("dillen.assembly.diplomacy::dissolve_alliance", italy, {germany});
            Pair(germany, italy, alliance, false, false);
            Apply("dillen.assembly.diplomacy::dissolve_alliance", italy, {germany}, nullptr, false);
            Reload(signedState);
        }
        signedPairs();
        Apply("dillen.assembly.diplomacy::cancel_nap", germany, {soviets}, nullptr, false);
        Apply("dillen.assembly.diplomacy::revoke_access", china, {soviets});
        Pair(soviets, china, passage, false, false);
        Apply("dillen.assembly.diplomacy::revoke_access", china, {soviets}, nullptr, false);
        const auto join = Send(italy, germany, "join_faction", 0.0);
        Require(Linked(join, "dillen.diplomacy.offered_faction", camp) && !Linked(italy, membership, camp),
            "membership must wait for the addressed faction leader");
        Reply(italy, germany, join, faction, true);
        Reload(Checkpoint());
        Require(Linked(italy, membership, camp) && Linked(join, "dillen.diplomacy.admitted_country", italy)
            && Receipt(italy, germany, "join_faction", "accepted") == join, "membership or admission receipt lost");
        Pair(germany, italy, alliance, false, false);
        Pair(soviets, china, passage, false, false);
        Pair(germany, soviets, pact, true, true);
    }
};

inline bool Check(host::StandaloneSession& session, const Countries& countries, std::uint64_t worldId,
    const kernel::AlgorithmExecutionPolicy& policy, const kernel::AlgorithmExecutionPolicy& commandPolicy, const Save& opening)
{
    const Scenario scenario{session.Runtime(), policy, countries, Entity{worldId}, commandPolicy};
    bool passed = false;
    try
    {
        std::map<std::string, std::size_t> primaryAims;
        std::size_t goalCount = 0, provinces = 0, areas = 0, targets = 0;
        for (const auto& definition : session.StaticDefinitions().All())
        {
            if (definition.type != kernel::StableStaticDefinitionTypeId("dillen.faction.aim")) continue;
            ++goalCount;
            const auto& fields = definition.fields;
            if (fields.at("primary") != Value(true)) continue;
            ++primaryAims[std::get<std::string>(fields.at("faction").data)];
            provinces += std::get<Value::List>(fields.at("controllers").data).size();
            areas += std::get<Value::List>(fields.at("areas").data).size();
            targets += std::get<Value::List>(fields.at("countries").data).size();
        }
        std::cout << "ASSEMBLY_VICTORY_AIMS definitions=" << goalCount << " factions=" << primaryAims.size()
            << " controllers=" << provinces << " areas=" << areas << " countries=" << targets << std::endl;
        Require(primaryAims.size() == 3 && primaryAims.at("axis") == 15 && primaryAims.at("allies") == 15
            && primaryAims.at("comintern") == 15 && provinces && areas && targets, "victory aim selection lost native targets");
        const auto conflict = scenario.History();
        scenario.ManifestAccess();
        scenario.Reload(opening);
        scenario.Prepare({"GER", "ITA"});
        const auto observer = countries.at("GER"), target = countries.at("ITA");
        const auto strategy = "dillen.diplomacy.offer_ai::strategy_pair";
        const auto prior = scenario.Standing(observer, target);
        const bool needsRating = !prior.count("friendliness") || !prior.count("antagonism");
        scenario.Predicate(strategy, "rankable", observer, {target}, needsRating);
        scenario.Apply(strategy, observer, {target}, nullptr, needsRating);
        const auto result = scenario.Standing(observer, target);
        Require(result.count("friendliness") && result.count("antagonism")
            && (needsRating || result == prior), "pair strategy scores missing or rerated");
        scenario.Predicate(strategy, "rankable", observer, {target}, false);
        std::cout << "ASSEMBLY_STRATEGY_PAIR initial=" << !needsRating << " rerate=blocked" << std::endl;
        for (const auto& entry : result)
            Require(entry.first.find("rank_") != 0, "AI ranking leaked temporary state");
        Require(result.at("history_value") == Value(200.0), "strategy modified a historical standing");
        scenario.Reload(opening);
        std::cout << "ASSEMBLY_DIPLOMACY_PHASE declaration" << std::endl;
        scenario.Declaration();
        scenario.Reload(opening);
        scenario.Prepare({"GER", "ITA"});
        std::cout << "ASSEMBLY_DIPLOMACY_PHASE treaties" << std::endl;
        scenario.Treaties();
        scenario.Reload(opening);
        scenario.Prepare({"CHI", "SOV"});
        scenario.CallAlly(conflict);
        passed = true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_DIPLOMACY_FAILED " << error.what() << std::endl;
    }
    try
    {
        scenario.Reload(opening);
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_DIPLOMACY_RESTORE_FAILED " << error.what() << std::endl;
        return false;
    }
    if (passed) std::cout << "ASSEMBLY_DIPLOMACY history=ok access=ok nap=ok alliance=ok faction=ok trade=ok call_ally=ok declaration=ok inbox=ok dissolution=ok opening=restored" << std::endl;
    return passed;
}

}
