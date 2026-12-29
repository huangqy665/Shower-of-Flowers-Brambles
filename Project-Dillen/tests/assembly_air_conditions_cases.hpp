#pragma once

#include <algorithm>
#include <cmath>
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

namespace dillen::tests::assembly_air_conditions {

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

template<typename Type>
inline const Type& Read(const Object& row, const std::string& key)
{
    const auto* member = row.get(key);
    const auto* result = member ? std::get_if<Type>(&member->data) : nullptr;
    Require(result != nullptr, "missing or mistyped " + key + "=" + Scenario::Describe(member));
    return *result;
}

inline Integer Cents(double amount)
{
    return std::llround(amount * 100);
}

inline Integer Product(Integer left, Integer right)
{
    return (left * right + 50) / 100;
}

inline void Expect(Integer actual, Integer expected, const std::string& field)
{
    Require(actual == expected, field + " expected=" + std::to_string(expected) + " actual=" + std::to_string(actual));
}

struct Weather
{
    const char* label;
    bool night;
    Integer temperature;
    Integer wind;
    Integer cloud;
    Integer precipitation;
    Integer air;
};

struct Formation
{
    Entity owner;
    Entity unit;
    Entity station;
    std::vector<Entity> wings;
};

struct Totals
{
    Integer shots;
    Integer hits;
    Integer strength;
    Integer organisation;
    std::map<std::uint64_t, std::pair<Integer, Integer>> health;
    std::map<std::uint64_t, Entity> targets;
};

struct Cases
{
    const Scenario& state;
    Entity world;
    Entity zone{};
    Entity battle{};
    std::vector<Formation> groups{};
    static constexpr const char* node = "dillen.force.node";
    static constexpr const char* air = "dillen.battle.sea_air";
    static constexpr const char* status = "dillen.battle.state";
    static constexpr const char* ledger = "dillen.battle.resolution";
    static constexpr const char* membership = "dillen.battle.member";
    static constexpr const char* climate = "dillen.weather.world";

    Integer Now() const
    {
        return state.Field<Integer>(world, "dillen.world.clock", "origin_units")
            + static_cast<Integer>(state.engine.Query().Tick()) - state.Field<Integer>(world, "dillen.world.clock", "origin_tick");
    }

    Entity Site(Entity owner, Integer id) const
    {
        for (const auto site : state.Related(owner, Scenario::control))
            if (state.Field<Integer>(site, Scenario::geography, "source_id") == id) return site;
        throw std::runtime_error("missing controlled air site " + std::to_string(id));
    }

    void Select(Entity owner, Entity station, std::size_t count, const Reference& model)
    {
        const auto distance = state.Distance(station, zone);
        assembly_service::SelectionTrace trace;
        for (const auto unit : state.Related(owner, "dillen.country.force_node"))
        {
            if (state.Field<std::string>(unit, node, "kind") != "air"
                || state.Field<std::string>(unit, Scenario::movement, "status") != "idle"
                || state.Field<std::string>(unit, Scenario::transport, "mission") != "none"
                || std::any_of(groups.begin(), groups.end(), [&](const Formation& group) { return group.unit == unit; })) continue;
            const auto wings = state.Related(unit, "dillen.force.parent", true);
            assembly_service::Deployment choice{owner, unit};
            if (wings.size() != count || !state.ReadParts(choice, false, trace) || distance <= 0 || distance >= choice.speed) continue;
            if (!std::all_of(wings.begin(), wings.end(), [&](Entity wing) {
                const auto& values = state.Field<Object>(wing, node, "values");
                const auto& actual = state.Field<Object>(wing, Scenario::transport, "actual");
                return values.get("type") && Read<Reference>(values, "type") == model && values.get("technology_components")
                    && actual.get("range") && std::floor(distance * 4) <= Read<double>(actual, "range");
            }) || !state.Predicate("dillen.force.movement::air_ready", state.Arguments(unit, {owner}))) continue;
            groups.push_back({owner, unit, station, wings});
            return;
        }
        throw std::runtime_error("no ready flight owner=" + std::to_string(owner.value) + " wings=" + std::to_string(count)
            + " distance=" + std::to_string(distance));
    }

    void Prepare(const Countries& countries)
    {
        const auto france = countries.at("FRA");
        const auto britain = countries.at("ENG");
        const auto patrol = Site(france, 9937);
        const auto watch = Site(britain, 9969);
        zone = Site(britain, 9954);
        Require(state.Related(zone, Scenario::location, true).empty() && state.Related(zone, "dillen.battle.field", true).empty(),
            "Kumasi airspace occupied before orders");
        state.Predicate("dillen.force.movement::sea_air_enemy", state.Arguments(france, {britain}), false);
        const auto fighter = state.SelectFlight(france);
        Require(fighter.unit.value != 0, "missing opening FRA fighter");
        const auto model = Read<Reference>(state.Field<Object>(fighter.wing, node, "values"), "type");
        Select(france, patrol, 1, model);
        Select(france, patrol, 2, model);
        Select(britain, watch, 1, model);
        Select(britain, watch, 1, model);
        for (const auto station : {patrol, watch})
            if (!state.Built(station, "air_base")) state.PrepareAirfield(station);
        kernel::WorldTransaction setup;
        for (const auto& group : groups)
        {
            auto members = group.wings;
            members.push_back(group.unit);
            for (const auto member : members)
                for (const auto* relation : {Scenario::location, Scenario::base})
                {
                    const auto previous = state.Related(member, relation);
                    Require(previous.size() <= 1, "ambiguous air station");
                    if (!previous.empty() && previous.front() == group.station) continue;
                    const auto type = kernel::StableRelationTypeId(relation);
                    if (!previous.empty()) setup.commands.push_back(kernel::WorldCommand::RemoveRelation(
                        kernel::StableRelationId(type, member, previous.front())));
                    setup.commands.push_back(kernel::WorldCommand::AddRelation(type, member, group.station));
                }
        }
        state.CommitContact(setup, world, france, britain);
    }

    void Order(const Formation& group, bool intercept) const
    {
        const auto* mode = intercept ? "air_intercept" : "air_superiority";
        const auto name = std::string("dillen.force.missions::") + mode;
        const auto arguments = state.Arguments(group.unit, {group.owner, zone});
        std::cout << "ASSEMBLY_AIR_CONDITIONS_ORDER unit=" << group.unit.value << " mode=" << mode
            << " wings=" << group.wings.size() << " units=" << Now() << std::endl;
        state.Predicate(name.c_str(), arguments, true);
        state.Apply(name.c_str(), arguments);
        Require(state.Field<bool>(group.unit, Scenario::mission, "enabled")
            && state.Field<std::string>(group.unit, Scenario::mission, "mode") == mode
            && state.Field<std::string>(group.unit, Scenario::mission, "phase") == (intercept ? "watch" : "patrol")
            && state.Field<Reference>(group.unit, Scenario::mission, "issuer") == state.Reference(group.owner)
            && state.Field<Reference>(group.unit, Scenario::mission, "outbound") == state.Reference(zone)
            && state.Related(group.unit, membership, true).empty(), name + " order not committed");
    }

    void CheckSides(std::size_t involved) const
    {
        const auto active = state.Related(zone, "dillen.battle.field", true);
        Require(active == std::vector<Entity>{battle} && state.Field<std::string>(battle, air, "domain") == "air"
            && state.Field<std::string>(battle, air, "phase") == "engaged", "split or missing air battle");
        const auto attacker = state.Field<Reference>(battle, air, "attacker_owner");
        const auto defender = state.Field<Reference>(battle, air, "defender_owner");
        Require(attacker != defender, "identical air opponents");
        std::size_t members = 0;
        for (std::size_t index = 0; index < involved; ++index)
        {
            const auto& group = groups.at(index);
            const auto attacking = attacker == state.Reference(group.owner);
            const auto side = attacking ? "dillen.battle.attacker" : "dillen.battle.defender";
            const auto history = attacking ? "dillen.battle.history_attacker" : "dillen.battle.history_defender";
            Require((attacking || defender == state.Reference(group.owner))
                && state.Related(group.unit, Scenario::location) == std::vector<Entity>{zone}
                && state.Related(group.unit, side, true) == active, "formation=" + std::to_string(group.unit.value)
                + " expected=" + side + " phase=" + state.Field<std::string>(group.unit, Scenario::mission, "phase")
                + " movement=" + state.Field<std::string>(group.unit, Scenario::movement, "status")
                + " memberships=" + std::to_string(state.Related(group.unit, membership, true).size()));
            const auto children = state.Related(group.unit, "dillen.force.parent", true);
            Require(std::is_permutation(children.begin(), children.end(), group.wings.begin(), group.wings.end()),
                "changed wing roster formation=" + std::to_string(group.unit.value));
            auto formation = group.wings;
            formation.push_back(group.unit);
            for (const auto member : formation)
            {
                Require(state.Related(member, membership, true) == active && state.Related(member, history, true) == active,
                    "missing or duplicate battle/history member " + std::to_string(member.value));
                ++members;
            }
        }
        Require(state.Related(battle, membership).size() == members && state.Field<List>(battle, ledger, "participants").size() == members
            && state.Related(battle, "dillen.battle.attacker").size() + state.Related(battle, "dillen.battle.defender").size() == involved,
            "unexpected participant count at " + std::to_string(Now()));
    }

    void Contact()
    {
        Order(groups[2], true);
        Order(groups[0], false);
        Order(groups[1], false);
        state.AdvanceHour();
        Require(state.Related(groups[0].unit, Scenario::location) == std::vector<Entity>{zone}
            && state.Related(groups[1].unit, Scenario::location) == std::vector<Entity>{zone}
            && state.Field<std::string>(groups[2].unit, Scenario::mission, "phase") == "scrambled"
            && state.Related(zone, "dillen.battle.field", true).empty(), "two patrols did not trigger a single scramble");
        state.AdvanceHour();
        const auto fights = state.Related(groups[2].unit, membership, true);
        Require(fights.size() == 1, "watch did not engage at " + std::to_string(Now()));
        battle = fights.front();
        CheckSides(3);
        Require(state.Field<Integer>(battle, air, "started_units") == Now() && state.Field<Integer>(battle, status, "hours") == 0
            && state.Field<Integer>(battle, status, "shot_count") == 0 && state.Related(groups[3].unit, membership, true).empty(),
            "premature fire or reserve entry");
        for (const auto& group : groups)
            for (const auto wing : group.wings)
                Require(state.Related(wing, "dillen.force.fire_target").empty(), "premature target " + std::to_string(wing.value));
        Order(groups[3], false);
    }

    Totals Snapshot() const
    {
        Totals totals{state.Field<Integer>(battle, status, "shot_count"), state.Field<Integer>(battle, status, "hit_count"),
            Cents(state.Field<double>(battle, status, "strength_loss")), Cents(state.Field<double>(battle, status, "organisation_loss")), {}, {}};
        for (const auto& group : groups)
            for (const auto wing : group.wings)
            {
                totals.health.emplace(wing.value, std::make_pair(Cents(state.Field<double>(wing, Scenario::military, "strength")),
                    Cents(state.Field<double>(wing, Scenario::military, "organisation"))));
                const auto targets = state.Related(wing, "dillen.force.fire_target");
                Require(targets.size() <= 1, "multiple fire targets " + std::to_string(wing.value));
                if (!targets.empty()) totals.targets.emplace(wing.value, targets.front());
            }
        return totals;
    }

    void SetWeather(const Weather& weather) const
    {
        const auto id = state.Field<Integer>(zone, Scenario::geography, "source_id");
        const auto pageKey = std::to_string((id - 1) / 512);
        const auto cellKey = std::to_string(id);
        auto tiles = state.Field<Object>(world, climate, "tiles");
        auto page = Read<Object>(tiles, pageKey);
        auto cells = Read<Object>(page, "cells");
        auto cell = Read<Object>(cells, cellKey);
        Expect(Read<Integer>(cell, "source_id"), id, "weather cell");
        cell["night"] = Value(weather.night);
        cell["temperature"] = Value(weather.temperature);
        cell["wind"] = Value(weather.wind);
        cell["cloud"] = Value(weather.cloud);
        cell["precipitation"] = Value(weather.precipitation);
        cells[cellKey] = Value(std::move(cell));
        page["cells"] = Value(std::move(cells));
        tiles[pageKey] = Value(std::move(page));
        const auto component = kernel::StableComponentTypeId(climate);
        const auto slot = state.engine.Catalog().ResolveComponentFieldSlot(component, 1, "tiles");
        Require(slot.has_value(), "weather tiles slot");
        kernel::WorldTransaction input;
        input.commands.push_back(kernel::WorldCommand::SetComponentField(world, component, *slot, Value(std::move(tiles))));
        const auto next = Now() + 1;
        Require(state.engine.ApplyImmediate(input, state.engine.Query().Tick() + 1) && Now() == next, "weather branch setup");
    }

    std::set<std::uint64_t> Enemies(Entity owner) const
    {
        std::set<std::uint64_t> enemies;
        for (const auto& other : groups)
            if (other.owner != owner)
                for (const auto opponent : other.wings) enemies.insert(opponent.value);
        return enemies;
    }

    void CheckPoolWrites(const runtime::SemanticTransactionResult& result, const char* pool, bool newHour) const
    {
        const auto component = kernel::StableComponentTypeId(Scenario::combat);
        const auto slot = state.engine.Catalog().ResolveComponentFieldSlot(component, 1, pool);
        Require(slot.has_value(), std::string("missing combat slot ") + pool);
        std::map<std::uint64_t, std::set<std::uint64_t>> pending;
        for (const auto& group : groups)
            for (const auto wing : group.wings) pending.emplace(wing.value, Enemies(group.owner));
        for (const auto& command : result.effects.commands)
        {
            const auto* write = std::get_if<kernel::ComponentSetFieldCommand>(&command.payload);
            if (!write || write->component != component || write->field != *slot) continue;
            const auto found = pending.find(write->owner.value);
            if (found == pending.end()) continue;
            const auto label = "wing=" + std::to_string(write->owner.value) + " " + pool;
            const auto* entries = std::get_if<List>(&write->value.Read().data);
            Require(entries != nullptr, label + " not a list");
            if (entries->empty()) continue;
            auto& unseen = found->second;
            Require(newHour && !unseen.empty(), label + " repeated selection");
            for (const auto& entry : *entries)
            {
                const auto* opponent = std::get_if<Reference>(&entry.data);
                Require(opponent != nullptr, label + " non-reference opponent=" + Scenario::Describe(&entry));
                Require(unseen.erase(opponent->value) == 1 && *opponent == state.Reference(Entity{opponent->value}),
                    label + " unexpected or repeated opponent=" + std::to_string(opponent->value));
            }
            if (!unseen.empty()) throw std::runtime_error(label + " missing opponent=" + std::to_string(*unseen.begin()));
        }
        if (newHour)
            for (const auto& [wing, unseen] : pending)
                Require(unseen.empty(), "wing=" + std::to_string(wing) + " missing " + pool + " write");
    }

    void AdvanceCombat() const
    {
        const auto newHour = state.Field<Integer>(battle, air, "last_units") != Now();
        const auto result = state.engine.ApplyContextProgram(kernel::StableContextProgramId("dillen.force.sea_air_combat::advance"),
            std::nullopt, state.Arguments(world, {}), state.engine.Query().Tick(), state.commandPolicy);
        Require(static_cast<bool>(result), "air advance hour=" + std::to_string(Now()) + " status="
            + std::to_string(static_cast<int>(result.status)) + " " + result.precondition.message + " " + result.effects.message);
        CheckPoolWrites(result, "opponents", newHour);
        CheckPoolWrites(result, "candidates", newHour);
    }

    void CheckModifiers(const Formation& group, Entity wing, const Object& weather) const
    {
        const auto label = "wing=" + std::to_string(wing.value) + " ";
        const auto& inputs = state.Field<Object>(wing, Scenario::combat, "inputs");
        const auto& actual = state.Field<Object>(wing, Scenario::combat, "attribute_snapshot");
        const auto& work = state.Field<Object>(wing, Scenario::combat, "work");
        const auto& scalars = state.Field<Object>(group.owner, "dillen.country.technology", "scalars");
        const Integer wings = group.owner == groups[0].owner ? 3 : 2;
        Expect(Read<Integer>(inputs, "stack_wings"), wings, label + "side wings");
        const auto radio = 100 + (scalars.get("combat_efficiency") ? Cents(Read<double>(scalars, "combat_efficiency")) : 0);
        const auto unstacked = Cents(Read<double>(inputs, "bomb_efficiency"));
        Require(radio >= 100 && unstacked > 0 && !Read<bool>(inputs, "is_bomber"), label + "opening fighter baseline");
        const auto base = (unstacked * 100 + radio / 2) / radio;
        Expect(Product(base, radio), unstacked, label + "pre-stack efficiency");
        const auto stacked = Product(base, 100 - 10 * (wings - 1));
        const auto defence = Product(Product(stacked, radio), 110);
        const auto attack = Product(defence, 120);
        Expect(Cents(Read<double>(inputs, "defence_efficiency")), defence, label + "stack/base defence");
        Expect(Cents(Read<double>(inputs, "attack_efficiency")), attack, label + "mission attack");
        Integer raw = attack * 10 * Read<Integer>(weather, "air") / 1000;
        if (Read<bool>(weather, "night"))
        {
            const bool attacking = state.Field<Reference>(battle, air, "attacker_owner") == state.Reference(group.owner);
            const auto adjustment = Cents(Read<double>(inputs, attacking ? "night_attack" : "night_defence")) * 10;
            const auto detection = Cents(Read<double>(actual, "air_detection")) / 10;
            Expect(Read<Integer>(inputs, "night_adjustment"), adjustment, label + "night adjustment");
            Expect(Read<Integer>(inputs, "detection_adjustment"), detection, label + "night detection");
            raw = raw * std::clamp<Integer>(500 + adjustment + detection, 10, 1000) / 1000;
        }
        else Require(!inputs.get("night_adjustment") && !inputs.get("detection_adjustment"), label + "stale night inputs");
        Expect(Read<Integer>(inputs, "weather_attack_raw"), raw, label + "weather attack milli");
        const auto leader = 100 + Cents(Read<double>(work, "leader_bonus"));
        const auto finalAttack = Product((raw + 5) / 10, leader);
        Expect(Cents(Read<double>(work, "attack_efficiency")), finalAttack, label + "fire efficiency");
        Expect(Cents(Read<double>(work, "defence_efficiency")), Product(defence, leader), label + "weather changed defence");
        const auto power = Cents(Read<double>(actual, "air_attack"));
        Expect(Cents(Read<double>(work, "attack")), power, label + "actual air attack");
        const auto worth = Product(power, finalAttack);
        const auto shots = Read<Integer>(work, "shots");
        Require(power > 0 && shots >= worth / 100 && shots <= (worth + 99) / 100,
            label + "shot roll worth_cents=" + std::to_string(worth) + " shots=" + std::to_string(shots));
    }

    void CheckHour(const Totals& before, Integer hours, const Weather* expected) const
    {
        CheckSides(groups.size());
        const auto now = Now();
        Expect(state.Field<Integer>(battle, status, "hours"), hours, "combat hours");
        Expect(state.Field<Integer>(battle, air, "last_units"), now, "battle advance");
        Expect(state.Field<Integer>(battle, air, "recorded_units"), now, "battle published");
        const auto& frame = state.Field<Object>(battle, air, "frame");
        const auto& weather = Read<Object>(frame, "weather");
        Expect(Read<Integer>(frame, "units"), now, "frame hour");
        Expect(Read<Integer>(weather, "source_id"), state.Field<Integer>(zone, Scenario::geography, "source_id"), "combat cell");
        const auto night = Read<bool>(weather, "night");
        Expect(Read<Integer>(weather, "night_penalty"), night ? -500 : 0, "night penalty");
        if (expected)
        {
            Require(night == expected->night, "wrong local day/night");
            Expect(Read<Integer>(weather, "air"), expected->air, "wind/cloud/rain/temperature");
        }
        const auto after = Snapshot();
        Integer shots = 0, hits = 0, strength = 0, organisation = 0;
        for (const auto& group : groups)
        {
            const auto enemies = Enemies(group.owner);
            for (const auto wing : group.wings)
            {
                const auto label = "wing=" + std::to_string(wing.value) + " ";
                for (const auto* stamp : {"inputs_units", "opponents_units", "target_units", "last_fire_units", "last_settle_units"})
                    Expect(state.Field<Integer>(wing, Scenario::combat, stamp), now, label + stamp);
                CheckModifiers(group, wing, weather);
                for (const auto* pool : {"opponents", "candidates"})
                    Require(state.Field<List>(wing, Scenario::combat, pool).empty(), label + pool + " not cleared after recording");
                const auto target = after.targets.find(wing.value);
                Require(target != after.targets.end(), label + "missing fire target");
                Require(enemies.count(target->second.value) == 1, label + "target outside enemy wings=" + std::to_string(target->second.value));
                if (before.targets.count(wing.value))
                    Require(target->second == before.targets.at(wing.value), label + "changed a live target");
                const auto& receipt = state.Field<Object>(wing, Scenario::combat, "receipt");
                const auto& settled = state.Field<Object>(wing, Scenario::combat, "settlement");
                const auto fired = Read<Integer>(receipt, "shots");
                const auto landed = Read<Integer>(receipt, "hits");
                const auto criticals = Read<Integer>(receipt, "criticals");
                const auto& engagement = state.Field<std::string>(battle, air, "identity");
                Require(Read<Integer>(receipt, "units") == now && Read<Integer>(settled, "units") == now
                    && Read<std::string>(receipt, "engagement") == engagement && Read<std::string>(settled, "engagement") == engagement
                    && Read<std::string>(receipt, "target_key") == state.Field<std::string>(target->second, node, "key")
                    && Read<std::string>(settled, "unit_key") == state.Field<std::string>(wing, node, "key")
                    && fired == Read<Integer>(state.Field<Object>(wing, Scenario::combat, "work"), "shots")
                    && criticals >= 0 && criticals <= landed && landed <= fired, label + "invalid fire or settlement receipt");
                const auto lostStrength = Cents(Read<double>(settled, "strength_loss"));
                const auto lostOrg = Cents(Read<double>(settled, "organisation_loss"));
                const auto& prior = before.health.at(wing.value);
                const auto& current = after.health.at(wing.value);
                Expect(prior.first - current.first, lostStrength, label + "strength debit");
                Expect(prior.second - current.second, lostOrg, label + "organisation debit");
                Require(lostStrength >= 0 && lostOrg >= 0 && state.Field<double>(wing, Scenario::military, "pending_strength") == 0
                    && state.Field<double>(wing, Scenario::military, "pending_organisation") == 0, label + "unsettled damage");
                shots += fired;
                hits += landed;
                strength += lostStrength;
                organisation += lostOrg;
            }
        }
        Expect(after.shots - before.shots, shots, "battle shots");
        Expect(after.hits - before.hits, hits, "battle hits");
        Expect(after.strength - before.strength, strength, "battle strength loss");
        Expect(after.organisation - before.organisation, organisation, "battle organisation loss");
        Require((hits == 0 && strength == 0 && organisation == 0) || (hits > 0 && strength > 0 && organisation > 0),
            "hits and settled losses disagree");
        std::cout << "ASSEMBLY_AIR_CONDITIONS_HOUR case=" << (expected ? expected->label : "live") << " battle=" << battle.value
            << " units=" << now << " air=" << Read<Integer>(weather, "air") << " night=" << night
            << " shots=" << shots << " hits=" << hits << " strength_cents=" << strength << " org_cents=" << organisation << std::endl;
    }

    List Proof() const
    {
        List proof{Value(state.Field<Object>(battle, air, "frame")), Value(state.Field<List>(battle, ledger, "participants")),
            Value(state.Field<List>(battle, ledger, "loss_events")), Value(state.Field<Integer>(battle, status, "hours")),
            Value(state.Field<Integer>(battle, status, "shot_count")), Value(state.Field<Integer>(battle, status, "hit_count")),
            Value(state.Field<double>(battle, status, "strength_loss")), Value(state.Field<double>(battle, status, "organisation_loss"))};
        for (const auto& group : groups)
            for (const auto wing : group.wings)
            {
                for (const auto* key : {"inputs", "work", "receipt", "settlement"})
                    proof.push_back(Value(state.Field<Object>(wing, Scenario::combat, key)));
                proof.push_back(Value(state.Field<List>(wing, Scenario::combat, "opponents")));
                proof.push_back(Value(state.Field<List>(wing, Scenario::combat, "candidates")));
                proof.push_back(Value(state.Reference(state.Related(wing, "dillen.force.fire_target").at(0))));
                proof.push_back(Value(state.Field<double>(wing, Scenario::military, "strength")));
                proof.push_back(Value(state.Field<double>(wing, Scenario::military, "organisation")));
            }
        return proof;
    }
};

inline bool Check(host::StandaloneSession& session, const Countries& countries, std::uint64_t worldId,
    const kernel::AlgorithmExecutionPolicy& policy, const kernel::AlgorithmExecutionPolicy& commandPolicy, const Save& opening)
{
    const Scenario state{session.Runtime(), policy, commandPolicy};
    const persistence::RuntimePersistenceService storage;
    const auto load = [&](const Save& bytes) {
        Require(static_cast<bool>(storage.Load(state.engine, bytes)), "air conditions load");
    };
    const auto save = [&] {
        Save bytes;
        Require(static_cast<bool>(storage.Save(state.engine, bytes)), "air conditions save");
        return bytes;
    };
    const char* stage = "opening";
    bool passed = false;
    try
    {
        load(opening);
        Cases cases{state, Entity{worldId}};
        state.CheckClock(cases.world);
        cases.Prepare(countries);
        stage = "patrol and interception";
        cases.Contact();
        stage = "reinforcement";
        const auto initial = cases.Snapshot();
        state.AdvanceHour();
        cases.CheckHour(initial, 1, nullptr);
        const auto engaged = save();
        const auto baseline = cases.Proof();
        const auto before = cases.Snapshot();
        const Weather matrix[] = {
            {"clear_day", false, 20000, 0, 0, 0, 1000},
            {"clear_night", true, 20000, 0, 0, 0, 1000},
            {"cold_rain_day", false, -5000, 10000, 800, 501, 325},
            {"cold_rain_night", true, -5000, 10000, 800, 501, 325},
            {"hot_wind_day", false, 30000, 30000, 400, 500, 10}
        };
        const auto& storm = matrix[3];
        List replay;
        bool damage = false;
        for (const auto& weather : matrix)
        {
            stage = weather.label;
            load(engaged);
            Require(cases.Proof() == baseline, "engaged checkpoint changed");
            cases.SetWeather(weather);
            cases.AdvanceCombat();
            cases.CheckHour(before, 2, &weather);
            const auto outcome = cases.Proof();
            const auto after = cases.Snapshot();
            if (after.hits > before.hits) damage = true;
            if (weather.air == 1000 && !weather.night)
                Require(after.shots > before.shots, "clear day produced no shots");
            if (&weather == &storm) replay = outcome;
            cases.AdvanceCombat();
            cases.CheckSides(cases.groups.size());
            Require(cases.Proof() == outcome, "duplicate fire, losses or history in one hour");
        }
        Require(damage, "no settled hits in weather matrix");
        stage = "storm replay";
        load(engaged);
        cases.SetWeather(storm);
        cases.AdvanceCombat();
        Require(cases.Proof() == replay, "air targets, random fire or losses changed on replay");
        passed = true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_AIR_CONDITIONS_FAILED " << stage << " " << error.what() << std::endl;
    }
    catch (...)
    {
        std::cerr << "ASSEMBLY_AIR_CONDITIONS_FAILED " << stage << " unexpected exception" << std::endl;
    }
    try
    {
        load(opening);
        Require(save() == opening, "opening bytes changed");
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_AIR_CONDITIONS_RESTORE_FAILED " << error.what() << std::endl;
        return false;
    }
    if (passed) std::cout << "ASSEMBLY_AIR_CONDITIONS_OK formations=4 wings=5 conditions=5 replay=ok restored=ok" << std::endl;
    return passed;
}

}
