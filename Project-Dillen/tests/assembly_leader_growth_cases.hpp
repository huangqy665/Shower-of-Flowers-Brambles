#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>
#include "assembly_combat_acceptance.hpp"
#include "assembly_diplomacy_acceptance.hpp"
#include "authoritative_world.hpp"

namespace dillen::tests::assembly_leader_growth {

using assembly_combat::Division;
using assembly_combat::Entity;
using assembly_combat::Equal;
using assembly_combat::Integer;
using assembly_combat::Object;
using assembly_combat::Require;
using assembly_combat::Value;
using assembly_diplomacy::Countries;
using assembly_diplomacy::Save;
using List = Value::List;

struct Cases
{
    const assembly_diplomacy::Scenario& state;
    const assembly_combat::Scenario& combat;
    static constexpr auto commander = "dillen.commander.state";
    static constexpr auto military = "dillen.force.military";
    static constexpr auto node = "dillen.force.node";
    static constexpr auto parent = "dillen.force.parent";
    static constexpr auto post = "dillen.force.commander";
    static constexpr auto assignment = "dillen.commander.assignment::assign";
    static constexpr auto hill = "land_combat:hill_fighter";
    static constexpr Integer scale = 32768;

    struct Officer
    {
        Entity unit, person;
        Integer skill, maximum, points, divisor;
    };

    struct Side
    {
        Entity country;
        Division division;
        Integer trait;
        Integer organisation;
        std::vector<Officer> officers;
        std::vector<Integer> experience;
    };

    static Integer Number(const Object& row, const char* key)
    {
        const auto* field = row.get(key);
        const auto* value = field ? std::get_if<Integer>(&field->data) : nullptr;
        Require(value != nullptr, std::string("missing integer ") + key);
        return *value;
    }

    static Integer Milli(double amount)
    {
        return std::llround(amount * 1000.0);
    }

    static double Display(Integer points)
    {
        return static_cast<double>((points * 100 + scale / 2) / scale) / 100.0;
    }

    const Object& Leader(Entity person) const
    {
        return combat.Field<Object>(person, commander, "values");
    }

    const Object& Progress(Entity person) const
    {
        return std::get<Object>(Leader(person).at("trait_progress").data);
    }

    Entity OpeningLeader(Entity country, Integer source, Integer skill, Integer floor) const
    {
        for (const auto person : combat.Related(country, "dillen.commander.country", true))
        {
            if (combat.Field<Integer>(person, "dillen.commander.identity", "source_id") != source) continue;
            const auto& values = Leader(person);
            Require(Number(values, "skill") == skill && values.at("experience") == Value(static_cast<double>(floor)),
                "wrong starting skill or experience floor for " + std::to_string(source));
            return person;
        }
        throw std::runtime_error("missing historical commander " + std::to_string(source));
    }

    Division Formation(Entity country, Integer location, const char* higher) const
    {
        for (const auto& division : combat.Roster(country))
        {
            const auto site = combat.Related(division.unit, "dillen.force.location").at(0);
            const auto parents = combat.Related(division.unit, parent);
            if (combat.Field<Integer>(site, "dillen.map.geography", "source_id") == location
                && division.regiments.size() >= 2 && parents.size() == 1
                && combat.Field<std::string>(parents.front(), node, "kind") == higher) return division;
        }
        throw std::runtime_error("missing ready historical formation at " + std::to_string(location));
    }

    void Assign(Entity country, Entity unit, Entity person) const
    {
        state.Apply(assignment, unit, {country, person});
        Require(combat.Related(unit, post) == std::vector<Entity>{person}
            && combat.Related(person, post, true) == std::vector<Entity>{unit}, "commander post not installed");
    }

    Side Snapshot(Entity country, const Division& division, Integer trait) const
    {
        Side side{country, division, trait, 0, {}, {}};
        for (const auto regiment : division.regiments)
        {
            side.organisation += Milli(combat.Field<double>(regiment, military, "organisation"));
            const auto* experience = combat.Field<Object>(regiment, node, "values").get("experience");
            const auto& record = combat.Field<Object>(regiment, military, "experience_record");
            const auto residual = record.count("residual_milli") ? Number(record, "residual_milli") : 0;
            side.experience.push_back((experience ? std::max<Integer>(0, Milli(std::get<double>(experience->data))) : 0)
                + residual);
        }
        Require(side.organisation > 0, "no enemy organisation to award experience");
        auto unit = division.unit;
        for (;;)
        {
            const auto leaders = combat.Related(unit, post);
            const auto parents = combat.Related(unit, parent);
            Require(leaders.size() <= 1 && parents.size() <= 1 && side.officers.size() < 5, "invalid land chain");
            Integer children = 0;
            for (const auto child : combat.Related(unit, parent, true))
            {
                const auto& kind = combat.Field<std::string>(child, node, "kind");
                if (kind != "regiment" && kind != "ship" && kind != "wing") ++children;
            }
            Officer officer{unit, {}, 0, 0, 0, unit == division.unit ? 1 : std::clamp<Integer>(children, 2, 5)};
            if (!leaders.empty())
            {
                officer.person = leaders.front();
                const auto& values = Leader(officer.person);
                officer.skill = Number(values, "skill");
                officer.maximum = Number(values, "max_skill");
                officer.points = values.count("experience15") ? Number(values, "experience15")
                    : std::llround(std::get<double>(values.at("experience").data) * scale);
            }
            side.officers.push_back(officer);
            if (parents.empty()) break;
            unit = parents.front();
        }
        return side;
    }

    void Hour(Entity battle, Integer hour) const
    {
        const auto next = state.engine.Query().Tick() + 1;
        const auto result = state.engine.RunTick(next);
        const auto descriptor = kernel::StableAlgorithmId("dillen.combat.tick");
        Integer calls = 0;
        for (const auto& invocation : state.engine.LastTickAlgorithms().invocations)
        {
            if (invocation.algorithm != descriptor) continue;
            ++calls;
            Require(static_cast<bool>(invocation), "combat tick line="
                + std::to_string(invocation.sourceSpan.begin.line) + " " + invocation.message);
        }
        Require(result && state.engine.Query().Tick() == next && calls == 1
            && combat.Field<Integer>(battle, "dillen.battle.state", "hours") == hour
            && combat.Field<Integer>(battle, "dillen.battle.state", "shot_count") > 0
            && combat.Field<std::string>(battle, "dillen.battle.state", "status") == "active",
            "expected live land battle at hour " + std::to_string(hour));
    }

    static Integer Gain(const Officer& officer, Integer amount)
    {
        const auto remaining = officer.maximum - officer.skill;
        auto factor = scale + remaining * remaining * scale / 5;
        if (remaining <= 0) factor /= 3;
        return factor * amount / scale;
    }

    Integer Award(const Side& side, const Side& enemy, Integer hour) const
    {
        const auto& receipt = combat.Field<Object>(side.division.unit, military, "experience_record");
        const auto units = Number(receipt, "units");
        const auto roll = Number(receipt, "roll");
        const auto count = static_cast<Integer>(enemy.division.regiments.size());
        const auto intensity = count * ((enemy.organisation / count) * scale / 1000) * 328 / scale;
        Require(units == combat.Field<Integer>(state.world, "dillen.world.clock", "origin_units") + hour
            && receipt.at("status") == Value("applied") && roll >= 1 && roll <= 6
            && Number(receipt, "intensity15") == intensity && intensity > 0, "land experience input or roll");
        Equal(std::get<double>(receipt.at("enemy_organisation").data), enemy.organisation / 1000.0, "enemy organisation");
        Equal(std::get<double>(receipt.at("trait_correction").data), side.trait / 1000.0, "commander XP trait");
        auto figure = std::min(intensity / 4, 6 * scale) / 3 + roll * scale;
        figure = (600 * scale / 1000) * figure / scale;
        figure = (scale + side.trait * scale / 1000) * figure / scale;
        figure = figure * 328 / scale;
        const auto brigadeGain = (figure * 1000 / scale) * 1800 / 1000;
        auto carried = figure * 240;
        Require(Number(receipt, "base_gain15") == carried && carried > 0
            && Number(receipt, "unit_gain_milli") == brigadeGain, "land gain does not match shared die");
        for (std::size_t index = 0; index < side.division.regiments.size(); ++index)
        {
            const auto regiment = side.division.regiments[index];
            const auto& part = combat.Field<Object>(regiment, military, "experience_record");
            const auto& values = combat.Field<Object>(regiment, node, "values");
            const auto after = Milli(std::get<double>(values.at("experience").data)) + Number(part, "residual_milli");
            Require(part.at("formation") == Value(state.Reference(side.division.unit)) && Number(part, "units") == units
                && Number(part, "gain_milli") == brigadeGain
                && after == std::min<Integer>(100000, side.experience[index] + brigadeGain), "regiment gain or residue");
        }
        const auto& recipients = std::get<List>(receipt.at("recipients").data);
        std::size_t received = 0;
        const auto direct = Gain(side.officers.front(), carried);
        for (const auto& officer : side.officers)
        {
            carried /= officer.divisor;
            if (!officer.person.value) continue;
            Require(received < recipients.size(), "missing commander in combat receipt");
            const auto& row = std::get<Object>(recipients.at(received++).data);
            Require(row.at("formation") == Value(state.Reference(officer.unit))
                && row.at("commander") == Value(state.Reference(officer.person))
                && Number(row, "input15") == carried, "wrong command recipient or share");
            const auto& values = Leader(officer.person);
            const auto points = officer.points + Gain(officer, carried);
            Require(Number(values, "experience15") == points && points > officer.points
                && Number(values, "skill") == officer.skill, "commander points or unexpected promotion");
            Equal(std::get<double>(values.at("experience").data), Display(points), "displayed experience");
            if (officer.unit != side.division.unit)
                Require(!values.count("trait_progress") || Number(Progress(officer.person), "duration") == 0,
                    "HQ banked a subordinate's battle hour");
        }
        Require(received == recipients.size() && Number(receipt, "carried_gain15") == carried, "extra command award");
        const auto& bank = Progress(side.officers.front().person);
        Require(Number(bank, "duration") == hour && Number(bank, "current_hour") == units % 24, "trait hour not banked once");
        return direct;
    }

    void Reappoint(const Side& side) const
    {
        const auto unit = side.division.unit;
        const auto person = side.officers.front().person;
        auto expected = Leader(person);
        const auto organisation = combat.Total(side.division, "organisation");
        const auto same = state.engine.ApplyContextProgram(kernel::StableContextProgramId(assignment), std::nullopt,
            state.Arguments(unit, {side.country, person}), state.engine.Query().Tick(), state.commandPolicy);
        Require(same && Leader(person) == expected, "identical appointment changed the trait bank");
        Equal(combat.Total(side.division, "organisation"), organisation, "repeated appointment organisation");
        state.Apply("dillen.commander.dismissal::dismiss", unit, {side.country});
        Require(combat.Related(unit, post).empty() && Leader(person) == expected, "dismissal changed the old leader");
        auto& tracker = std::get<Object>(expected.at("trait_progress").data);
        tracker["duration"] = Value(Integer{0});
        tracker["current_hour"] = Value(Integer{-1});
        Assign(side.country, unit, person);
        Require(Leader(person) == expected, "appointment did not reset only uncounted hours");
    }

    void Withdraw(Entity battle, const Side& side, Integer amount) const
    {
        const auto person = side.officers.front().person;
        const auto points = Number(Leader(person), "experience15");
        state.Apply("dillen.assembly.battle::retreat", battle, {side.country});
        const auto& tracker = Progress(person);
        const auto& progress = std::get<Object>(tracker.at("progress").data);
        const auto& traits = std::get<List>(tracker.at("traits").data);
        Require(combat.Related(side.division.unit, "dillen.battle.member", true).empty()
            && combat.Field<bool>(side.division.unit, "dillen.force.movement", "withdrawing")
            && Number(tracker, "duration") == 0 && Number(progress, hill) == amount
            && !progress.count("land_combat:mountaineer") && Number(Leader(person), "experience15") == points,
            "retreat did not count the defender's hill hour exactly once");
        Require(std::count(traits.begin(), traits.end(), Value("hill_fighter")) == (amount == 100000 ? 1 : 0)
            && std::count(traits.begin(), traits.end(), Value("old_guard")) == 1
            && std::count(traits.begin(), traits.end(), Value("defensive_doctrine")) == 1, "wrong trait acquisition");
    }

    void Boundaries(Entity battle, const Side& attack, const Side& defence, Integer attackGain, Integer defenceGain) const
    {
        const auto attacker = attack.officers.front().person;
        const auto defender = defence.officers.front().person;
        const auto threshold = 2000 * scale;
        kernel::WorldTransaction setup;
        const auto prepare = [&](Entity person, Integer points, bool nearTrait) {
            auto values = Leader(person);
            values["experience15"] = Value(points);
            values["experience"] = Value(Display(points));
            if (nearTrait)
            {
                Object progress;
                progress[hill] = Value(Integer{99900});
                Object tracker;
                tracker["progress"] = Value(std::move(progress));
                tracker["duration"] = Value(Integer{0});
                tracker["current_hour"] = Value(Integer{-1});
                values["trait_progress"] = Value(std::move(tracker));
            }
            state.TradeField(setup, person, commander, "values", Value(std::move(values)));
        };
        prepare(attacker, threshold - attackGain + 1, false);
        prepare(defender, threshold - defenceGain, true);
        Require(static_cast<bool>(state.engine.ApplyImmediate(setup, state.engine.Query().Tick())), "near-threshold fixture");
        Hour(battle, 1);
        Require(Number(Leader(attacker), "experience15") == threshold + 1 && Number(Leader(attacker), "skill") == 2
            && Number(Leader(defender), "experience15") == threshold && Number(Leader(defender), "skill") == 1,
            "skill must increase strictly above the Q15 floor, not at equality");
        Withdraw(battle, defence, 100000);
        Reappoint(defence);
    }

    void Run(const char*& stage) const
    {
        const auto china = state.countries.at("CHI"), communists = state.countries.at("CHC");
        const auto genius = OpeningLeader(communists, 4000003, 1, 1000);
        const auto guard = OpeningLeader(china, 50169, 1, 1000);
        const auto general = OpeningLeader(china, 50048, 1, 1000);
        const auto army = OpeningLeader(communists, 76336, 4, 8000);
        const auto group = OpeningLeader(communists, 76312, 5, 12000);
        const auto theatre = OpeningLeader(communists, 76331, 6, 18000);
        const auto admiral = OpeningLeader(china, 50356, 1, 1000);
        const auto airman = OpeningLeader(china, 50370, 2, 2000);
        const auto navalBefore = Leader(admiral), airBefore = Leader(airman);
        stage = "appointment";
        const auto attack = Formation(communists, 5335, "corps");
        const auto defence = Formation(china, 7209, "theatre");
        Assign(communists, attack.unit, genius);
        Assign(china, defence.unit, guard);
        Assign(china, combat.Related(defence.unit, parent).front(), general);
        const auto region = kernel::StableEntityId(kernel::StableEntityDefinitionId(
            kernel::StableEntityTypeId("dillen.map.region"), "dillen.map.region_5540"));
        Require(combat.EmptyLand(region) && state.Linked(china, "dillen.country.controls_region", region)
            && combat.Field<std::string>(region, "dillen.map.geography", "terrain") == "hills", "opening hill site 5540");
        stage = "engagement";
        kernel::WorldTransaction undo;
        combat.Position(attack, defence, region, undo);
        state.Apply("dillen.combat::land", attack.unit, {communists, defence.unit, state.world});
        const auto battles = combat.Related(region, "dillen.battle.field", true);
        Require(battles.size() == 1, "land command did not open one battle");
        const auto battle = battles.front();
        const auto attackers = Snapshot(communists, attack, 300);
        const auto defenders = Snapshot(china, defence, -500);
        const auto& chain = attackers.officers;
        Require(chain.size() == 5 && chain[0].person == genius && !chain[1].person.value
            && chain[2].person == army && chain[3].person == group && chain[4].person == theatre
            && chain[3].divisor == 2 && chain[4].divisor == 2, "CHC opening army command chain");
        Require(defenders.officers.size() == 2 && defenders.officers[0].person == guard
            && defenders.officers[1].person == general && defenders.officers[1].divisor == 5, "CHI theatre share");
        stage = "battle_hour";
        const auto ready = state.Checkpoint();
        Hour(battle, 1);
        stage = "attacker_experience";
        const auto attackGain = Award(attackers, defenders, 1);
        stage = "defender_experience";
        const auto defenceGain = Award(defenders, attackers, 1);
        Require(Leader(admiral) == navalBefore && Leader(airman) == airBefore, "unrelated officer changed");
        const auto completed = state.Checkpoint();
        stage = "replay";
        state.Reload(ready);
        Hour(battle, 1);
        Require(state.Checkpoint() == completed, "land hour diverged after restoring pre-battle-hour save");
        stage = "second_hour";
        const auto renewedAttack = Snapshot(communists, attack, 300);
        const auto renewedDefence = Snapshot(china, defence, -500);
        Hour(battle, 2);
        Award(renewedAttack, renewedDefence, 2);
        Award(renewedDefence, renewedAttack, 2);
        stage = "trait_count";
        Withdraw(battle, defenders, 200);
        Require(Number(Progress(genius), "duration") == 2, "defender departure counted attacker hours");
        Reappoint(attackers);
        Reappoint(defenders);
        stage = "threshold_fixture";
        state.Reload(ready);
        Boundaries(battle, attackers, defenders, attackGain, defenceGain);
        const auto earned = Leader(guard);
        state.Reload(state.Checkpoint());
        Require(Leader(guard) == earned, "earned trait did not persist");
        std::cout << "ASSEMBLY_LEADER_GROWTH relocated=5335,7209->5540 hours=2 recipients=4,2 tactical_genius_gain15="
            << attackGain << " old_guard_gain15=" << defenceGain << " hill_progress=200 replay=ok"
            << " boundary_fixture=strict_skill_and_trait reappointment=ok" << std::endl;
    }
};

inline bool Check(host::StandaloneSession& session, const Countries& countries, std::uint64_t worldId,
    const kernel::AlgorithmExecutionPolicy& policy, const kernel::AlgorithmExecutionPolicy& commandPolicy,
    const Save& opening, const presentation::GuiAssetCatalog& guiAssets, const presentation::LocalisationCsvCatalog& localisation)
{
    const char* stage = "opening";
    try
    {
        world::AuthoritativeWorld branch;
        runtime::KernelRuntime sandbox(branch, session.Runtime().Catalog(), runtime::WorldEventRetention::DispatchOnly);
        const assembly_diplomacy::Scenario state{sandbox, policy, countries, Entity{worldId}, commandPolicy};
        const assembly_combat::Scenario combat{sandbox, commandPolicy, session, guiAssets, localisation};
        state.Reload(opening);
        Cases{state, combat}.Run(stage);
        return true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_LEADER_GROWTH_FAILED " << stage << " " << error.what() << std::endl;
        return false;
    }
}

}
