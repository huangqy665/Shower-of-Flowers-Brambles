#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>
#include "assembly_diplomacy_acceptance.hpp"

namespace dillen::tests::assembly_exile {

using assembly_diplomacy::Countries;
using assembly_diplomacy::Entity;
using assembly_diplomacy::Require;
using assembly_diplomacy::Save;
using assembly_diplomacy::Scenario;
using assembly_diplomacy::Value;
using Object = Value::Object;
using Setup = kernel::WorldTransaction;
using Command = kernel::WorldCommand;

struct Cases
{
    const Scenario& state;
    static constexpr auto lifecycle = "dillen.country.lifecycle";
    static constexpr auto capital = "dillen.country.capital_region";
    static constexpr auto seat = "dillen.country.acting_capital";
    static constexpr auto title = "dillen.country.owns_region";
    static constexpr auto control = "dillen.country.controls_region";
    static constexpr auto camp = "dillen.country.in_faction";
    static constexpr auto generation = "dillen.diplomacy.faction_seat";
    static constexpr auto objectives = "dillen.country.allied_objectives";
    static constexpr auto node = "dillen.force.node";
    static constexpr auto military = "dillen.force.military";
    static constexpr auto modernization = "dillen.force.modernization";

    void Commit(Setup& setup, const std::string& stage) const
    {
        const auto result = state.engine.ApplyImmediate(setup, state.engine.Query().Tick());
        Require(static_cast<bool>(result), stage + " setup status=" + std::to_string(static_cast<int>(result.status))
            + " command=" + std::to_string(result.commandIndex));
    }

    void Invoke(const char* operation, Entity subject, const std::string& stage) const
    {
        const std::string name = std::string("dillen.events.exile::") + operation;
        const auto result = state.engine.ApplyContextProgram(kernel::StableContextProgramId(name), std::nullopt,
            state.Arguments(subject, {}), state.engine.Query().Tick(), state.commandPolicy);
        Require(static_cast<bool>(result), stage + " " + name + " status="
            + std::to_string(static_cast<int>(result.status)) + " " + result.precondition.message + " " + result.effects.message);
    }

    bool Exiled(Entity country) const
    {
        return std::get<bool>(state.Field(country, lifecycle, "government_in_exile").data);
    }

    std::vector<Entity> Targets(Entity country, const char* relation) const
    {
        const auto& relations = state.engine.Query().Relations();
        std::vector<Entity> targets;
        for (const auto edge : relations.Outgoing(kernel::StableRelationTypeId(relation), country))
        {
            const auto* record = relations.Find(edge);
            Require(record != nullptr, std::string("missing edge: ") + relation);
            targets.push_back(record->target);
        }
        return targets;
    }

    void Remove(Setup& setup, Entity source, const char* relation, Entity target) const
    {
        const auto& relations = state.engine.Query().Relations();
        for (const auto edge : relations.Outgoing(kernel::StableRelationTypeId(relation), source))
        {
            const auto* record = relations.Find(edge);
            if (record && record->target == target)
            {
                setup.commands.push_back(Command::RemoveRelation(edge));
                return;
            }
        }
        throw std::runtime_error(std::string("cannot remove missing relation: ") + relation);
    }

    Value Definition(const char* type, const std::string& name) const
    {
        const auto kind = kernel::StableStaticDefinitionTypeId(type);
        const auto id = kernel::StableStaticDefinitionId(kind, name);
        const auto* definition = state.engine.Catalog().FindStaticDefinition(id);
        Require(definition && definition->type == kind, "missing definition: " + name);
        return Value(kernel::MakeStaticDefinitionReference(kind, id));
    }

    Entity Part(Entity country, const char* key) const
    {
        const auto type = Definition("dillen.unit.definition", std::string("dillen.unit.") + key);
        for (const auto unit : Targets(country, "dillen.country.force_node"))
        {
            const auto& fields = std::get<Object>(state.Field(unit, node, "values").data);
            if (fields.count("type") && fields.at("type") == type) return unit;
        }
        throw std::runtime_error(std::string("missing opening unit: ") + key);
    }

    void CheckSeat(Entity country) const
    {
        const auto site = state.Target(country, capital);
        Require(!Exiled(country) && state.Target(country, seat) == site
            && state.Field(country, "dillen.diplomacy.threat_origin", "seat") == state.Field(site, "dillen.map.geography", "source_id")
            && state.Field(country, "dillen.country.daily", "capital_lost") == Value(false),
            "exit did not restore declared capital and clear exile");
    }

    void CheckBrigades() const
    {
        const auto siam = state.countries.at("SIA");
        const auto command = Part(siam, "hq_brigade"), line = Part(siam, "infantry_brigade");
        const auto light = Part(siam, "garrison_brigade");
        const auto lightType = Definition("dillen.unit.definition", "dillen.unit.For_the_occasion_brigade");
        const auto ship = Part(siam, "light_cruiser"), wing = Part(siam, "interceptor");
        const auto foreign = Part(state.countries.at("PAR"), "hq_brigade");
        const auto otherValues = state.Field(foreign, node, "values");
        const auto commandParent = state.Target(command, "dillen.force.parent");
        const auto originalType = Definition("dillen.unit.definition", "dillen.unit.hq_brigade");
        const auto militia = Definition("dillen.unit.definition", "dillen.unit.militia_brigade");
        const auto host = state.Target(state.countries.at("ENG"), capital);
        state.Apply("dillen.country.seats::move", siam, {host});

        auto details = std::get<Object>(state.Field(command, node, "values").data);
        Object equipment;
        for (const auto key : {"mobile_warfare", "elastic_defence", "delay_doctrine", "integrated_support_doctrine",
                "central_planning", "mass_assault", "large_front", "guerilla_warfare"})
            equipment[key] = Value(std::int64_t{0});
        equipment["large_front"] = Value(std::int64_t{1});
        details["technology_components"] = Value(equipment);
        details["experience"] = Value(0.375);
        const auto progress = [&](const char* key, std::int64_t level, std::int64_t amount) {
            return Value(Object{{"technology", Definition("dillen.technology.definition", std::string("dillen.technology.") + key)},
                {"level", Value(level)}, {"progress_raw", Value(amount)}, {"last_day", Value(std::int64_t{0})}});
        };
        const auto held = progress("large_front", 1, 347);
        Setup setup;
        state.TradeField(setup, command, node, "values", Value(details));
        state.TradeField(setup, command, modernization, "components",
            Value(Object{{"large_front", held}, {"elastic_defence", progress("elastic_defence", 0, 130)}}));
        state.TradeField(setup, command, military, "paid_attributes_ready", Value(false));
        auto lightDetails = std::get<Object>(state.Field(light, node, "values").data);
        const auto& catalog = state.engine.Catalog();
        Object lightEquipment;
        for (const auto index : catalog.StaticDefinitionIndexesOfType(kernel::StableStaticDefinitionTypeId("dillen.technology.definition")))
        {
            const auto technology = catalog.StaticDefinitions().at(index).id;
            const auto slot = catalog.ResolveStaticDefinitionFieldSlot(technology, "for_the_occasion_brigade");
            if (!slot || !catalog.FindStaticDefinitionValue(technology, *slot)) continue;
            const auto key = catalog.ResolveStaticDefinitionFieldSlot(technology, "source_key");
            const auto* name = key ? catalog.FindStaticDefinitionValue(technology, *key) : nullptr;
            Require(name != nullptr, "missing exercise technology key");
            lightEquipment.emplace(std::get<std::string>(name->data), Value(std::int64_t{0}));
        }
        lightDetails["type"] = lightType;
        lightDetails["technology_components"] = Value(std::move(lightEquipment));
        lightDetails.erase("technology_model");
        state.TradeField(setup, light, node, "values", Value(std::move(lightDetails)));
        state.TradeField(setup, light, military, "paid_attributes_ready", Value(false));
        for (const auto part : {command, line, ship, wing})
        {
            state.TradeField(setup, part, military, "strength", Value(80.0));
            state.TradeField(setup, part, military, "organisation", Value(92.0));
            state.TradeField(setup, part, military, "highest_strength", Value(part == command ? 5.0 : 85.0));
        }
        Commit(setup, "SIA figures");
        Invoke("leave", siam, "not exiled");
        Require(state.Target(siam, seat) == host && state.Field(command, node, "values") == Value(details)
            && state.Field(line, military, "strength") == Value(80.0), "leave changed a non-exile");

        Setup exile;
        state.TradeField(exile, siam, lifecycle, "government_in_exile", Value(true));
        Commit(exile, "SIA exile");
        Invoke("leave", siam, "SIA return");
        CheckSeat(siam);
        const auto& result = std::get<Object>(state.Field(command, node, "values").data);
        Require(result.at("type") == militia && result.at("experience") == Value(0.375)
            && state.Target(command, "dillen.force.parent") == commandParent && !result.count("technology_model"),
            "HQ with negative own consumption did not convert in place");
        const auto& levels = std::get<Object>(result.at("technology_components").data);
        Require(levels.size() == 7 && levels.at("large_front") == Value(std::int64_t{1})
            && !levels.count("elastic_defence") && levels.at("peoples_army") == Value(std::int64_t{0})
            && state.Field(command, modernization, "components") == Value(Object{{"large_front", held}}),
            "HQ conversion lost shared levels/progress or retained incompatible technology");
        const auto& combat = std::get<Object>(state.Field(command, military, "combat_values").data);
        Require(state.Field(command, military, "paid_definition") == militia
            && state.Field(command, military, "paid_supply_nonpositive") == Value(false)
            && std::get<Object>(combat.at("service_profile").data).at("definition") == militia
            && state.Field(command, military, "strength") == Value(30.0)
            && state.Field(command, military, "organisation") == Value(20.0)
            && state.Field(command, military, "highest_strength") == Value(30.0), "militia figures or profile stale");
        const auto& figures = std::get<Object>(state.Field(line, military, "paid_attributes").data);
        Require(std::get<Object>(state.Field(line, node, "values").data).at("type")
                == Definition("dillen.unit.definition", "dillen.unit.infantry_brigade")
            && state.Field(line, military, "paid_supply_nonpositive") == Value(false)
            && state.Field(line, military, "strength") == figures.at("max_strength")
            && state.Field(line, military, "organisation") == figures.at("default_organisation")
            && state.Field(line, military, "highest_strength") == Value(85.0), "unchanged land brigade not held to own figures");
        Require(std::get<Object>(state.Field(light, node, "values").data).at("type") == lightType
            && state.Field(light, military, "paid_attributes_ready") == Value(true)
            && state.Field(light, military, "paid_supply_nonpositive") == Value(false)
            && std::get<Object>(state.Field(light, military, "paid_attributes").data).at("supply_consumption") == Value(0.05)
            && std::get<Object>(state.Field(light, "dillen.supply.unit", "inputs").data).at("base_supplies") == Value(0.05),
            "positive sub-minimum supply cost was not floored or caused brigade conversion");
        for (const auto part : {ship, wing})
            Require(state.Field(part, military, "strength") == Value(80.0)
                && state.Field(part, military, "organisation") == Value(92.0), "exit modified a non-land unit");
        Require(state.Field(foreign, node, "values") == otherValues
            && std::get<Object>(otherValues.data).at("type") == originalType, "SIA conversion reached PAR");
    }

    void CheckLiberation() const
    {
        const auto country = state.countries.at("PAR"), liberator = state.countries.at("ALB");
        const auto home = state.Target(country, capital), brigade = Part(country, "hq_brigade");
        state.Apply("dillen.country.seats::move", country, {state.Target(liberator, capital)});
        Setup transfer;
        state.TradeField(transfer, country, lifecycle, "government_in_exile", Value(true));
        Remove(transfer, country, control, home);
        transfer.commands.push_back(Command::AddRelation(kernel::StableRelationTypeId(control), liberator, home));
        Commit(transfer, "liberation");
        state.Apply("dillen.assembly.sovereignty::liberate", liberator, {country});
        CheckSeat(country);
        Require(state.Linked(country, control, home) && Targets(country, "dillen.diplomacy.overlord").empty(),
            "unaffiliated liberation failed to return capital or created a dependency");
        Require(std::get<Object>(state.Field(brigade, node, "values").data).at("type")
            == Definition("dillen.unit.definition", "dillen.unit.militia_brigade"),
            "liberation cleared exile before returning the brigades");
    }

    Entity Conflict() const
    {
        const auto& relations = state.engine.Query().Relations();
        for (const auto edge : relations.Incoming(kernel::StableRelationTypeId("dillen.war.attacker"), state.countries.at("CHI")))
        {
            const auto* record = relations.Find(edge);
            if (record && state.Linked(record->source, "dillen.war.defender", state.countries.at("CHC"))) return record->source;
        }
        throw std::runtime_error("missing opening CHI/CHC war");
    }

    void CheckSwap() const
    {
        const auto country = state.countries.at("PAR"), holder = state.countries.at("GER");
        const auto neutral = state.countries.at("ALB"), host = state.Target(state.countries.at("ENG"), capital);
        const auto home = state.Target(country, capital), faction = state.Target(holder, camp);
        const auto command = Part(country, "hq_brigade");
        const auto war = Conflict();
        auto provinces = Targets(country, title);
        const auto position = std::find(provinces.begin(), provinces.end(), home);
        Require(provinces.size() == 8 && position != provinces.end() && Targets(country, camp).empty()
            && Targets(neutral, camp).empty(), "PAR/ALB opening territory or membership changed");
        std::iter_swap(provinces.begin(), position);
        const auto occupy = [&](Setup& setup, std::size_t index, Entity from, Entity to) {
            Remove(setup, from, control, provinces.at(index));
            setup.commands.push_back(Command::AddRelation(kernel::StableRelationTypeId(control), to, provinces.at(index)));
        };
        const auto blocked = [&](Setup& setup, const std::string& stage) {
            Commit(setup, stage);
            Invoke("swap_daily", state.world, stage);
            Require(Exiled(country) && state.Target(country, seat) == host
                && Targets(country, "dillen.diplomacy.overlord").empty(), stage + ": unexpected takeover");
        };

        state.Apply("dillen.country.seats::move", country, {host});
        Setup unaligned;
        state.TradeField(unaligned, country, lifecycle, "government_in_exile", Value(true));
        for (std::size_t index = 0; index < 4; ++index) occupy(unaligned, index, country, neutral);
        blocked(unaligned, "both factions empty");

        Setup minority;
        for (std::size_t index = 0; index < 3; ++index) occupy(minority, index, neutral, holder);
        blocked(minority, "declared capital but only 3/8");

        Setup sameFaction;
        occupy(sameFaction, 3, neutral, holder);
        sameFaction.commands.push_back(Command::AddRelation(kernel::StableRelationTypeId(camp), country, faction));
        blocked(sameFaction, "same real faction");

        Setup opposed;
        Remove(opposed, country, camp, faction);
        opposed.commands.push_back(Command::AddRelation(kernel::StableRelationTypeId("dillen.war.attacker"), war, country));
        opposed.commands.push_back(Command::AddRelation(kernel::StableRelationTypeId("dillen.war.defender"), war, holder));
        blocked(opposed, "opposite sides at war");

        const auto now = std::get<std::int64_t>(state.Field(state.world, "dillen.world.clock", "origin_units").data);
        const auto stamp = [&](Setup& setup, Entity owner, const char* other, std::int64_t age) {
            const auto* record = "dillen.diplomacy.war_record";
            auto dates = std::get<Object>(state.Field(owner, record, "last_war").data);
            dates[other] = Value(now - age);
            state.TradeField(setup, owner, record, "last_war", Value(std::move(dates)));
        };
        Setup truce;
        Remove(truce, war, "dillen.war.attacker", country);
        Remove(truce, war, "dillen.war.defender", holder);
        stamp(truce, country, "GER", 2399);
        blocked(truce, "2399h exile truce");

        Setup permitted;
        stamp(permitted, country, "GER", 2400);
        stamp(permitted, holder, "PAR", 1);
        Commit(permitted, "2400h truce boundary");
        state.Predicate("dillen.diplomacy.settlement::truce", "trigger", country, {holder}, false);
        state.Predicate("dillen.diplomacy.settlement::truce", "trigger", holder, {country}, true);
        state.Predicate("dillen.assembly.sovereignty::release", "bond_safe", holder, {country}, true);
        Invoke("swap_daily", state.world, "PAR 4/8");
        CheckSeat(country);
        Require(state.Target(country, "dillen.diplomacy.overlord") == holder && state.Target(country, camp) == faction
            && state.Linked(country, title, home) && state.Linked(country, control, home), "4/8 did not make puppet and restore core");
        state.Pair(holder, country, "dillen.diplomacy.alliance", true, true);
        Require(std::get<Object>(state.Field(command, node, "values").data).at("type")
            == Definition("dillen.unit.definition", "dillen.unit.militia_brigade"), "swap skipped zero-supply opening HQ");

        Setup unaffiliated;
        state.TradeField(unaffiliated, country, lifecycle, "government_in_exile", Value(true));
        for (std::size_t index = 0; index < 4; ++index) occupy(unaffiliated, index, country, neutral);
        Commit(unaffiliated, "unaffiliated successor");
        Require(state.Field(country, generation, "generation") != Value(std::int64_t{0}), "missing prior faction seat");
        Invoke("swap_daily", state.world, "ALB replaces GER");
        CheckSeat(country);
        Require(state.Target(country, "dillen.diplomacy.overlord") == neutral && Targets(country, camp).empty()
            && state.Field(country, generation, "generation") == Value(std::int64_t{0}), "unaffiliated holder left stale faction seat");
        state.Pair(holder, country, "dillen.diplomacy.alliance", false, false);
        state.Pair(neutral, country, "dillen.diplomacy.alliance", true, true);
    }

    void CheckReturn() const
    {
        std::vector<Entity> members{state.countries.at("ALB"), state.countries.at("PAN"), state.countries.at("PAR")};
        const auto position = [&](Entity country) {
            return std::get<std::int64_t>(state.Field(country, "dillen.country.identity", "registry_position").data);
        };
        std::sort(members.begin(), members.end(), [&](Entity left, Entity right) { return position(left) < position(right); });
        const auto earlier = members[0], leader = members[1], later = members[2];
        const auto host = state.countries.at("ENG"), faction = state.Target(host, camp);
        const auto site = state.Target(host, capital), war = Conflict();
        Require(position(earlier) >= 0 && position(earlier) < position(leader) && position(leader) < position(later),
            "missing or ambiguous country registry order");
        Setup join;
        for (const auto member : members)
        {
            Require(Targets(member, camp).empty(), "expected unaffiliated opening country");
            state.Apply("dillen.country.seats::move", member, {site});
            join.commands.push_back(Command::AddRelation(kernel::StableRelationTypeId(camp), member, faction));
            state.TradeField(join, member, lifecycle, "government_in_exile", Value(true));
            const std::int64_t rank = member == leader ? -3 : member == later ? -2 : -1;
            state.TradeField(join, member, generation, "generation", Value(rank));
        }
        join.commands.push_back(Command::AddRelation(kernel::StableRelationTypeId("dillen.war.attacker"), war, leader));
        state.TradeField(join, host, objectives, "asking", Value(Value::List{Value(Object{
            {"country", Value(state.Reference(leader))}, {"province", Value(state.Reference(site))}})}));
        state.TradeField(join, leader, objectives, "asked", Value(Value::List{Value(Object{
            {"requester", Value(state.Reference(host))}, {"province", Value(state.Reference(site))}})}));
        Commit(join, "exiled faction succession");
        state.Predicate("dillen.diplomacy.faction::country", "leads", leader, {}, true);
        state.Predicate("dillen.diplomacy.faction::country", "leads", later, {}, false);
        Invoke("return_daily", state.world, "registry-ordered succession");
        Require(Exiled(earlier) && state.Linked(earlier, camp, faction) && state.Target(earlier, seat) == site,
            "return revisited an earlier non-leader");
        for (const auto member : {leader, later})
        {
            CheckSeat(member);
            Require(Targets(member, camp).empty() && state.Field(member, generation, "generation") == Value(std::int64_t{0}),
                "current or succeeding leader retained faction seat");
        }
        Require(state.Linked(war, "dillen.war.attacker", leader) && state.Linked(host, camp, faction)
            && state.Field(host, objectives, "asking") == Value(Value::List{})
            && state.Field(leader, objectives, "asked") == Value(Value::List{}),
            "faction departure changed war participation or left objectives");
        Invoke("return_daily", state.world, "following day");
        CheckSeat(earlier);
        Require(Targets(earlier, camp).empty(), "first member did not return on its next visit");
    }
};

inline bool Check(host::StandaloneSession& session, const Countries& countries, std::uint64_t worldId,
    const kernel::AlgorithmExecutionPolicy& policy, const kernel::AlgorithmExecutionPolicy& commandPolicy, const Save& opening)
{
    const Scenario state{session.Runtime(), policy, countries, Entity{worldId}, commandPolicy};
    const Cases cases{state};
    const char* stage = "brigades";
    bool passed = false;
    try
    {
        const auto reset = [&] {
            Require(static_cast<bool>(persistence::RuntimePersistenceService{}.Load(state.engine, opening)), "opening load");
        };
        reset();
        cases.CheckBrigades();
        stage = "liberation";
        cases.CheckLiberation();
        state.Reload(state.Checkpoint());
        stage = "swap_daily";
        reset();
        cases.CheckSwap();
        stage = "return_daily";
        reset();
        cases.CheckReturn();
        passed = true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_EXILE_FAILED " << stage << " " << error.what() << std::endl;
    }
    try
    {
        state.Reload(opening);
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_EXILE_RESTORE_FAILED " << error.what() << std::endl;
        return false;
    }
    if (passed) std::cout << "ASSEMBLY_EXILE leave=ok swap_daily=ok return_daily=ok" << std::endl;
    return passed;
}

}
