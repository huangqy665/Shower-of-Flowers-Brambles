#pragma once

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>
#include "assembly_raid_cases.hpp"
#include "authoritative_world.hpp"

namespace dillen::tests::assembly_patrol {

using assembly_raid::Countries;
using assembly_raid::Entity;
using assembly_raid::Integer;
using assembly_raid::List;
using assembly_raid::Object;
using assembly_raid::Read;
using assembly_raid::Reference;
using assembly_raid::Require;
using assembly_raid::Save;
using assembly_raid::Scenario;
using assembly_raid::Value;

struct Cases
{
    const Scenario& state;
    const Countries& countries;
    Entity world;
    static constexpr auto order = "dillen.force.missions::naval_order";
    static constexpr auto move = "dillen.force.missions::naval_move";
    static constexpr auto halt = "dillen.force.movement::halt";
    static constexpr auto mission = Scenario::mission;
    static constexpr auto movement = Scenario::movement;
    static constexpr auto node = "dillen.force.node";
    static constexpr auto shadow = "dillen.force.shadow_target";

    static Entity Region(Integer number)
    {
        return kernel::StableEntityId(kernel::StableEntityDefinitionId(kernel::StableEntityTypeId("dillen.map.region"),
            "dillen.map.region_" + std::to_string(number)));
    }

    const Entity france = countries.at("FRA"), britain = countries.at("ENG"), germany = countries.at("GER");
    const Entity water = Region(10533), next = Region(10532), farSea = Region(10531);
    Entity patrol{}, ally{}, first{}, second{};

    Save Checkpoint() const
    {
        Save bytes;
        const auto report = persistence::RuntimePersistenceService{}.Save(state.engine, bytes);
        Require(static_cast<bool>(report), "patrol save: " + report.message);
        return bytes;
    }

    void Load(const Save& bytes) const
    {
        const auto report = persistence::RuntimePersistenceService{}.Load(state.engine, bytes);
        Require(static_cast<bool>(report), "patrol load: " + report.message);
    }

    Entity Fleet(Entity country, Integer origin) const
    {
        const auto port = Region(origin);
        Entity found{};
        for (const auto fleet : state.Related(country, "dillen.country.force_node"))
        {
            if (state.Field<std::string>(fleet, node, "kind") != "navy"
                || state.Related(fleet, Scenario::location) != std::vector<Entity>{port}
                || state.Field<std::string>(fleet, movement, "status") != "idle"
                || state.Field<bool>(fleet, mission, "enabled") || !state.Related(fleet, "dillen.force.carried_by", true).empty()
                || !state.SurfaceFleet(fleet)
                || !state.Predicate("dillen.force.movement::fleet_ready", state.Arguments(fleet, {country}))) continue;
            Require(!found.value, "ambiguous surface fleet at " + std::to_string(origin));
            found = fleet;
        }
        Require(found.value != 0, "missing ready surface fleet at " + std::to_string(origin));
        return found;
    }

    void Peace() const
    {
        Require(!state.Predicate("dillen.force.movement::sea_air_enemy", state.Arguments(germany, {france}))
            && !state.Predicate("dillen.force.movement::sea_air_enemy", state.Arguments(germany, {britain})),
            "patrol fixture must be at peace");
        for (const auto unit : {patrol, ally, first, second})
            Require(state.Related(unit, "dillen.battle.member", true).empty(), "peacetime contact started combat");
        Require(state.Related(water, "dillen.battle.field", true).empty(), "unexpected battle at 10533");
    }

    void Prepare()
    {
        state.CheckClock(world);
        Require(state.Field<Integer>(world, "dillen.world.clock", "origin_units") == Integer{1936 - 1} * 365 * 24
            && state.Field<Integer>(world, "dillen.world.clock", "origin_tick") == static_cast<Integer>(state.engine.Query().Tick()),
            "expected 1936.1.1 opening");
        Require(state.Predicate("dillen.force.movement::sea_air_friend", state.Arguments(britain, {france}))
            && !state.Predicate("dillen.force.movement::sea_air_friend", state.Arguments(germany, {france}))
            && !state.Predicate("dillen.force.movement::sea_air_friend", state.Arguments(germany, {britain})),
            "expected friendly ENG and non-friendly GER");
        for (const auto site : {water, next, farSea})
            Require(state.Field<Integer>(site, Scenario::geography, "is_sea") == 1
                && state.Related(site, Scenario::location, true).empty(), "occupied North Sea fixture");
        patrol = Fleet(france, 4229);
        ally = Fleet(britain, 6320);
        first = Fleet(germany, 1570);
        second = Fleet(germany, 1527);
        kernel::WorldTransaction setup;
        assembly_raid::Cases stations{state, world, france, germany};
        const auto position = [&](Entity country, Entity fleet, Integer home, Entity site) {
            const auto port = Region(home);
            Require(state.Built(port, "naval_base") && state.Related(port, Scenario::control, true) == std::vector<Entity>{country},
                "expected controlled naval base " + std::to_string(home));
            stations.sea = site;
            stations.Position(setup, fleet, port);
        };
        position(france, patrol, 2195, water);
        position(britain, ally, 2021, water);
        position(germany, first, 1570, next);
        position(germany, second, 1570, next);
        Require(static_cast<bool>(state.engine.ApplyImmediate(setup, state.engine.Query().Tick())), "North Sea deployment");
        std::cout << "ASSEMBLY_PATROL_FIXTURE sea=10533 FRA=" << patrol.value << " ENG=" << ally.value
            << " GER_first=" << first.value << " GER_second=" << second.value << std::endl;
        Peace();
    }

    void Level(Entity observer, int level, Entity site = {}) const
    {
        const auto args = state.Arguments(site.value ? site : water, {observer});
        Require(state.Predicate("dillen.intelligence.sea::known_presence", args) == (level >= 2)
            && state.Predicate("dillen.intelligence.sea::full_observation", args) == (level == 9),
            "wrong presence/full observation for " + std::to_string(observer.value));
        for (const int threshold : {1, 2, 3, 9})
        {
            const auto name = "dillen.intelligence.province::level_" + std::to_string(threshold);
            Require(state.Predicate(name.c_str(), args) == (level >= threshold),
                name + " wrong for " + std::to_string(observer.value) + " expected level=" + std::to_string(level));
        }
    }

    void Rebuild(int expected) const
    {
        auto limits = state.commandPolicy;
        limits.instructionBudget = 64000000;
        const auto result = state.engine.ApplyContextProgram(kernel::StableContextProgramId("dillen.intelligence.province::rebuild"),
            std::nullopt, state.Arguments(world, {}), state.engine.Query().Tick(), limits);
        Require(static_cast<bool>(result), "province rebuild: " + result.precondition.message + " " + result.effects.message);
        const auto& retained = state.Field<Object>(water, "dillen.map.intelligence", "retained");
        Require(Read<Integer>(retained, "FRA") == expected && Read<Integer>(retained, "ENG") == 2,
            "wrong published levels for patrol or its ally");
        Level(france, expected);
        Level(britain, 2);
    }

    runtime::SemanticEffectArguments Request(Entity fleet, Entity actor, Integer stance) const
    {
        auto args = state.Arguments(fleet, {actor, water});
        args.inputs.emplace("request", Value(Object{{"kind", Value("naval_patrol")},
            {"province", Value(state.Field<Integer>(water, Scenario::geography, "source_id"))},
            {"stance", Value(stance)}, {"priority", Value(Integer{1})}}));
        return args;
    }

    const Object& Station(Entity fleet) const { return state.Field<Object>(fleet, mission, "station"); }

    Integer Now() const
    {
        return state.Field<Integer>(world, "dillen.world.clock", "origin_units")
            + static_cast<Integer>(state.engine.Query().Tick()) - state.Field<Integer>(world, "dillen.world.clock", "origin_tick");
    }

    Integer Entry(Entity fleet) const
    {
        return Read<Integer>(state.Field<Object>(fleet, Scenario::combat, "work"), "sea_entry");
    }

    void Target(Entity fleet, Entity expected) const
    {
        const auto links = state.Related(fleet, shadow);
        const auto label = "fleet=" + std::to_string(fleet.value) + " expected shadow=" + std::to_string(expected.value);
        Require(links == (expected.value ? std::vector<Entity>{expected} : std::vector<Entity>{}), label + " relation");
        for (const auto other : {first, second})
        {
            const auto watchers = state.Related(other, shadow, true);
            Require(std::count(watchers.begin(), watchers.end(), fleet) == (expected == other ? 1 : 0),
                label + " wrong incoming watcher");
        }
    }

    void Checked(Entity fleet, std::optional<Integer> changed) const
    {
        const auto& station = Station(fleet);
        Require(Read<Integer>(station, "shadow_checked_units") == Now(), "patrol did not check this hour");
        const auto* stamp = station.get("shadow_changed_units");
        Require(changed ? stamp && *stamp == Value(*changed) : !stamp,
            "missing or repeated PATROLTRACK at " + std::to_string(Now()));
    }

    void StationHour() const
    {
        const auto hour = Now();
        Require(state.engine.ApplyImmediate(kernel::WorldTransaction{}, state.engine.Query().Tick() + 1)
            && Now() == hour + 1, "patrol clock did not advance");
        const auto result = state.engine.ApplyContextProgram(kernel::StableContextProgramId("dillen.force.sea_air_lifecycle::advance"),
            std::nullopt, state.Arguments(world, {}), state.engine.Query().Tick(), state.commandPolicy);
        Require(static_cast<bool>(result), "station hour line=" + std::to_string(result.effects.sourceSpan.begin.line)
            + " " + result.precondition.message + " " + result.effects.message);
    }

    runtime::SemanticTransactionResult Patrol(Entity fleet, Entity actor, Integer stance) const
    {
        const auto args = Request(fleet, actor, stance);
        Require(state.Predicate(order, args), "actual naval_patrol refused");
        auto result = state.engine.ApplyContextProgram(kernel::StableContextProgramId(order), std::nullopt, args,
            state.engine.Query().Tick(), state.commandPolicy);
        Require(static_cast<bool>(result), "naval_patrol line=" + std::to_string(result.effects.sourceSpan.begin.line)
            + " " + result.precondition.message + " " + result.effects.message);
        Require(state.Field<bool>(fleet, mission, "enabled") && state.Field<std::string>(fleet, mission, "mode") == "naval_patrol"
            && state.Field<std::string>(fleet, mission, "phase") == "cruise"
            && state.Field<Reference>(fleet, mission, "issuer") == state.Reference(actor)
            && state.Field<Reference>(fleet, mission, "outbound") == state.Reference(water)
            && state.Field<Integer>(fleet, mission, "stance") == stance && state.Field<Integer>(fleet, mission, "priority") == 1,
            "patrol order did not round-trip");
        if (state.Related(fleet, shadow).empty()) Checked(fleet, std::nullopt);
        else Checked(fleet, Now());
        return result;
    }

    void Cancel() const
    {
        state.Apply(move, state.Arguments(patrol, {france, next}));
        Require(!state.Field<bool>(patrol, mission, "enabled")
            && state.Field<std::string>(patrol, mission, "mode") == "none"
            && state.Field<std::string>(patrol, mission, "phase") == "cancelled",
            "replacing patrol with naval_move did not cancel it");
        Target(patrol, {});
        state.Apply(halt, state.Arguments(patrol, {france}));
        Require(state.Field<std::string>(patrol, movement, "status") == "idle"
            && state.Related(patrol, Scenario::location) == std::vector<Entity>{water}, "halt displaced patrol");
    }

    void NoContact() const
    {
        const auto wrong = Request(patrol, germany, 0);
        Require(!state.Predicate(order, wrong), "foreign actor may order French patrol");
        const auto before = state.engine.Query().Revision();
        const auto denied = state.engine.ApplyContextProgram(kernel::StableContextProgramId(order), std::nullopt, wrong,
            state.engine.Query().Tick(), state.commandPolicy);
        Require(denied.status == runtime::SemanticTransactionStatus::PreconditionRejected
            && denied.precondition.outcome == kernel::AlgorithmSemanticPredicateOutcome::NoMatch
            && state.engine.Query().Revision() == before, "foreign order not rejected atomically");
        const auto draws = Draws();
        Patrol(patrol, france, 0);
        Target(patrol, {});
        Target(ally, {});
        Require(Draws() == draws, "friendly or remote fleet caused a spotting roll");
        Level(france, 2);
        Level(britain, 2);
        Peace();
        Cancel();
    }

    std::vector<Entity> Route(Entity unit) const
    {
        std::vector<Entity> result;
        for (const auto& step : state.Field<List>(unit, movement, "route"))
        {
            const auto waypoint = Read<Reference>(std::get<Object>(step.data), "province");
            const Entity site{waypoint.value};
            Require(waypoint == state.Reference(site), "untyped route waypoint");
            result.push_back(site);
        }
        return result;
    }

    void Sail(Entity actor, Entity fleet, Entity destination) const
    {
        state.Apply(move, state.Arguments(fleet, {actor, destination}));
        Require(Route(fleet) == std::vector<Entity>{destination}, "expected one adjacent sailing leg");
        for (int hour = 0; hour < 8 && state.Field<std::string>(fleet, movement, "status") == "moving"; ++hour)
            state.AdvanceHour();
        Require(state.Related(fleet, Scenario::location) == std::vector<Entity>{destination}
            && state.Field<std::string>(fleet, movement, "status") != "moving" && Entry(fleet) > 0,
            "fleet failed to register arrival: " + std::to_string(fleet.value));
        Peace();
    }

    std::uint64_t Draws() const
    {
        const auto* stream = state.engine.RngSnapshot().Find(kernel::StableRngStreamId("dillen.combat.random"));
        Require(stream != nullptr, "missing combat RNG stream");
        return stream->drawCount;
    }

    void Acquire() const
    {
        Sail(germany, first, water);
        Level(france, 2);
        for (int attempt = 1; attempt <= 48; ++attempt)
        {
            const auto before = Draws();
            Patrol(patrol, france, 2);
            Require(Draws() > before, "passive patrol skipped the real spotting roll");
            if (!state.Related(patrol, shadow).empty())
            {
                Target(patrol, first);
                Level(france, 9);
                Level(britain, 2);
                Peace();
                std::cout << "ASSEMBLY_PATROL_ACQUIRED passive=1 attempts=" << attempt << std::endl;
                return;
            }
            Target(patrol, {});
            Level(france, 2);
            const auto missed = Draws();
            Cancel();
            Patrol(patrol, france, 2);
            Target(patrol, {});
            Require(Draws() == missed, "same-hour patrol rerolled a missed contact");
            Cancel();
            state.AdvanceHour();
        }
        throw std::runtime_error("no passive shadow after 48 hourly sightings");
    }

    Integer AllyThreshold(Integer factor) const
    {
        Level(britain, 2);
        const auto component = kernel::StableComponentTypeId(Scenario::combat);
        const auto slot = state.engine.Catalog().ResolveComponentFieldSlot(component, 1, "work");
        Require(slot.has_value() && !state.Field<Object>(ally, Scenario::combat, "work").count("sighting"),
            "expected fresh British spotting work");
        const auto result = Patrol(ally, britain, 0);
        if (!state.Related(ally, shadow).empty()) Target(ally, first);
        for (const auto& command : result.effects.commands)
        {
            const auto* write = std::get_if<kernel::ComponentSetFieldCommand>(&command.payload);
            if (!write || write->owner != ally || write->component != component || write->field != *slot) continue;
            const auto& work = std::get<Object>(write->value.Read().data);
            if (!work.count("sighting")) continue;
            Require(Read<Integer>(work, "shadow_factor") == factor && Read<Integer>(work, "sight_divisor") == 2,
                "wrong shadow factor for the stationary quarry");
            return Read<Integer>(work, "sighting");
        }
        throw std::runtime_error("no British ship-pair spotting threshold");
    }

    void Spotting() const
    {
        const auto held = Checkpoint();
        const auto draws = Draws();
        const auto boosted = AllyThreshold(2);
        Target(patrol, first);
        Load(held);
        Target(patrol, first);
        Cancel();
        Require(Draws() == draws, "replacement consumed a spotting roll");
        const auto ordinary = AllyThreshold(1);
        Target(patrol, {});
        Require(ordinary > 1 && boosted >= 2 * ordinary && boosted <= 2 * ordinary + 2,
            "first ship pair not doubled: ordinary=" + std::to_string(ordinary) + " shadowed=" + std::to_string(boosted));
        Load(held);
        Target(patrol, first);
        Target(ally, {});
        Require(Draws() == draws, "spotting branch leaked random draws");
        Rebuild(9);
        std::cout << "ASSEMBLY_PATROL_SPOTTING ordinary=" << ordinary << " shadowed=" << boosted << std::endl;
    }

    void Arrivals() const
    {
        const auto acquired = Now();
        const auto round = Route(patrol);
        Checked(patrol, acquired);
        StationHour();
        Target(patrol, first);
        Checked(patrol, acquired);
        Require(Route(patrol) == round, "stationary shadow started another patrol round");
        Cancel();
        Sail(germany, second, water);
        Require(Entry(first) < Entry(second), "second German arrival did not receive a later sea_entry");
        Level(france, 9);
        Patrol(patrol, france, 0);
        Target(patrol, first);
        Require(Now() > acquired, "no gap before reacquiring the same fleet");
        Cancel();
        Sail(germany, first, next);
        Sail(germany, first, water);
        Require(Entry(first) > Entry(second), "returning fleet kept its old sea_entry");
        Level(france, 9);
        Patrol(patrol, france, 0);
        Target(patrol, second);
        Peace();
    }

    void Follow() const
    {
        Target(patrol, second);
        const auto acquired = Now();
        Checked(patrol, acquired);
        const auto round = Route(patrol);
        const bool channel = !round.empty() && round.front() == next;
        const auto leg = channel ? Region(14150) : next;
        const auto goal = channel ? Region(10536) : farSea;
        state.Apply(move, state.Arguments(second, {germany, goal}));
        Require(Route(second) == std::vector<Entity>{leg, goal}, "quarry must have two distinct sailing legs");
        StationHour();
        Target(patrol, second);
        Checked(patrol, acquired);
        Require(state.Field<bool>(patrol, mission, "enabled")
            && state.Field<std::string>(patrol, mission, "mode") == "naval_patrol"
            && state.Field<Reference>(patrol, mission, "outbound") == state.Reference(water)
            && state.Field<Reference>(patrol, Scenario::transport, "destination") == state.Reference(leg)
            && Route(patrol) == std::vector<Entity>{leg}, "patrol must follow only the next leg");
        std::cout << "ASSEMBLY_PATROL_FOLLOW leg=" << state.Field<Integer>(leg, Scenario::geography, "source_id")
            << " goal=" << state.Field<Integer>(goal, Scenario::geography, "source_id") << std::endl;
        Peace();
    }

    void Replay() const
    {
        const auto ordered = Checkpoint();
        Follow();
        const auto expected = Route(patrol);
        const auto draws = Draws();
        Load(ordered);
        Target(patrol, second);
        Level(france, 9);
        Follow();
        Require(Route(patrol) == expected && Draws() == draws, "follow diverged after reload");
        Cancel();
        Rebuild(2);
        Target(patrol, {});
        Level(france, 0, next);
        Sail(france, patrol, next);
        Target(patrol, {});
        Level(france, 2, next);
        Require(Read<Integer>(state.Field<Object>(next, "dillen.map.intelligence", "retained"), "FRA") == 2,
            "unassigned fleet did not publish level 2 on entering 10532");
    }
};

inline bool Check(host::StandaloneSession& session, const Countries& countriesToCheck, std::uint64_t worldId,
    const kernel::AlgorithmExecutionPolicy& policy, const kernel::AlgorithmExecutionPolicy& commandPolicy, const Save& opening)
{
    const char* stage = "opening";
    try
    {
        world::AuthoritativeWorld branch;
        runtime::KernelRuntime sandbox(branch, session.Runtime().Catalog(), runtime::WorldEventRetention::DispatchOnly);
        const Scenario state{sandbox, policy, commandPolicy};
        Cases cases{state, countriesToCheck, Entity{worldId}};
        cases.Load(opening);
        cases.Prepare();
        stage = "friendly_only";
        cases.NoContact();
        stage = "passive";
        cases.Acquire();
        stage = "shadow_multiplier";
        cases.Spotting();
        stage = "arrival_order";
        cases.Arrivals();
        stage = "follow_replay";
        cases.Replay();
        stage = "rollback";
        cases.Load(opening);
        cases.Target(cases.patrol, {});
        Require(state.Related(cases.patrol, Scenario::location) == std::vector<Entity>{Cases::Region(4229)}
            && !state.Field<bool>(cases.patrol, Scenario::mission, "enabled"), "opening rollback failed");
        std::cout << "ASSEMBLY_PATROL peace=ok passive=ok friendly=ignored arrival_order=ok first_leg=ok "
            "change_stamp=ok intel=2/9/2 new_sea=2 reload=ok rollback=ok" << std::endl;
        return true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_PATROL_FAILED " << stage << " " << error.what() << std::endl;
        return false;
    }
}

}
