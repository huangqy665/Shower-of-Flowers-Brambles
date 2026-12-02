#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "round9_defection_cycle.hpp"
#include "algorithm_runtime.hpp"

namespace dillen::apps {

using RoundNineCommanderCompiler = std::function<kernel::AlgorithmSemanticContextTransaction(
    const std::string& effect, const std::string& subjectType, const std::string& library)>;

namespace round9_commander_detail {

using Value = kernel::MechanismValue;
using Entity = kernel::EntityId;
using Fixture = round9_defection_detail::Fixture;

inline void Require(bool accepted, const std::string& message)
{
    if (!accepted) throw std::runtime_error("round9 commander acceptance: " + message);
}

inline const Value& Member(const Value& object, const std::string& key)
{
    const auto* found = NativeWorldInspector::Member(&object, key);
    Require(found != nullptr, "missing authoritative member: " + key);
    return *found;
}

inline double Decimal(const Value& value) { return std::get<double>(value.data); }
inline std::int64_t Integer(const Value& value) { return std::get<std::int64_t>(value.data); }

inline double UnitExperience(const Fixture& fixture, Entity unit)
{
    const auto* value = NativeWorldInspector::Member(
        &fixture.Field(unit, "dillen.force.node", "values"), "experience");
    Require(value && std::holds_alternative<double>(value->data) && Decimal(*value) >= 0.0,
        "missing initialized unit experience: unit=" + std::to_string(unit.value));
    return Decimal(*value);
}

inline runtime::SemanticEffectArguments Arguments(const Fixture& fixture, Entity subject)
{
    const auto* entity = fixture.world.Entities().Find(subject);
    Require(entity != nullptr, "subject entity is absent");
    runtime::SemanticEffectArguments arguments;
    arguments.subject = runtime::SemanticScopeSubject{
        kernel::AlgorithmSemanticScopeSubjectKind::Entity, entity->type.value, subject.value, {}};
    return arguments;
}

inline runtime::SemanticTransactionResult Execute(Fixture& fixture,
    const kernel::AlgorithmSemanticContextTransaction& program, Entity subject,
    const kernel::AlgorithmExecutionPolicy& policy)
{
    auto arguments = Arguments(fixture, subject);
    for (const auto& role : program.effects.subject.roles)
    {
        if (role.schema.name == "world") arguments.roles.push_back(std::vector<kernel::MechanismReference>{
            {kernel::MechanismReferenceKind::Entity, kernel::StableEntityTypeId("dillen.world.state").value,
                NativeWorldClockBinding().entity.value}});
        else arguments.roles.push_back(std::nullopt);
    }
    return fixture.runtime.ApplySemanticTransaction(program, arguments, fixture.world.Tick(), policy);
}

inline void Accepted(const runtime::SemanticTransactionResult& result, const std::string& stage,
    std::ostream& output)
{
    output << "ROUND9 COMMANDER COST " << stage << " committed=" << static_cast<bool>(result)
        << " instructions=" << result.budget.instructionsConsumed << '\n' << std::flush;
    Require(static_cast<bool>(result), stage + ": " + result.precondition.message + " | " + result.effects.message);
}

inline kernel::AlgorithmExecutionPolicy CombatPolicy(const Fixture& fixture)
{
    const auto* descriptor = fixture.session.Catalog().FindAlgorithm(kernel::StableAlgorithmId("dillen.combat.tick"), 1);
    Require(descriptor != nullptr, "frozen combat tick is absent");
    return descriptor->executionPolicy;
}

inline kernel::MechanismInstanceId IsolateCombatScheduler(Fixture& fixture, std::ostream& output)
{
    bool needsCreate = false;
    for (const auto& entry : fixture.runtime.Snapshot().All())
        needsCreate = needsCreate || entry.second.lifecycle == kernel::MechanismLifecycleState::Created;
    if (needsCreate)
    {
        std::uint64_t completed = 0;
        std::string message;
        const bool advanced = host::AdvanceWorldClock(fixture.runtime, NativeWorldClockBinding(), 1, completed, message);
        Require(advanced && completed == 1, "actual clone startup tick failed: " + message);
        for (const auto& invocation : fixture.runtime.LastCreateAlgorithms().invocations)
            Require(static_cast<bool>(invocation), "actual startup create failed: " + invocation.message);
        for (const auto& entry : fixture.runtime.Snapshot().All())
            Require(!entry.second.algorithmFault.isolated, "startup tick isolated a mounted mechanism: "
                + std::to_string(entry.second.id.value));
        output << "ROUND9 COMMANDER STARTUP real clone tick=" << fixture.world.Tick()
            << " create_invocations=" << fixture.runtime.LastCreateAlgorithms().invocations.size()
            << "; existing mounts initialized before isolation; live session unchanged.\n" << std::flush;
    }
    kernel::MechanismInstanceId combat;
    std::vector<kernel::MechanismCommand> pause;
    for (const auto& entry : fixture.runtime.Snapshot().All())
    {
        const auto& instance = entry.second;
        if (instance.algorithm == kernel::StableAlgorithmId("dillen.combat.tick"))
        {
            Require(!combat && instance.lifecycle == kernel::MechanismLifecycleState::Active
                && instance.algorithmInitialized && !instance.algorithmFault.isolated,
                "combat scheduler is duplicated, inactive or isolated");
            combat = instance.id;
        }
        else if (instance.lifecycle == kernel::MechanismLifecycleState::Active)
            pause.push_back(kernel::MechanismCommand::TransitionLifecycle(instance.id,
                kernel::MechanismLifecycleState::Paused));
        else
        {
            Require(instance.lifecycle != kernel::MechanismLifecycleState::Created,
                "uninitialized foreign mechanism prevents isolated combat scheduling");
            if (instance.algorithm && kernel::IsTerminalMechanismLifecycleState(instance.lifecycle))
            {
                const auto* descriptor = fixture.session.Catalog().FindAlgorithm(instance.algorithm, instance.algorithmVersion);
                Require(!descriptor || !kernel::HasAlgorithmEntryPoint(descriptor->entryPoints,
                    kernel::AlgorithmEntryPoint::Destroy), "foreign destroy stage prevents isolated combat scheduling");
            }
        }
    }
    Require(static_cast<bool>(combat), "combat scheduler instance is absent");
    if (!pause.empty())
        Require(static_cast<bool>(fixture.runtime.ApplyMechanismImmediate(pause, fixture.world.Tick())),
            "cannot pause other mechanisms in the isolated combat clone");
    output << "ROUND9 COMMANDER ISOLATION paused=" << pause.size()
        << "; real KernelRuntime scheduler, only combat remains active; live session unchanged.\n" << std::flush;
    return combat;
}

inline void ExecuteCombatStage(Fixture& fixture, kernel::MechanismInstanceId combat, std::ostream& output)
{
    Require(fixture.world.Tick() < std::numeric_limits<std::uint64_t>::max(), "combat scheduler tick overflow");
    const auto nextTick = fixture.world.Tick() + 1;
    Require(fixture.runtime.Commands().Empty(), "queued external commands prevent isolated combat scheduling");
    for (const auto& event : fixture.world.AlgorithmEvents().Pending())
        Require(event.dueTick > nextTick, "due external event prevents isolated combat scheduling");
    const auto* previousRng = fixture.runtime.RngSnapshot().Find(kernel::StableRngStreamId("dillen.combat.random"));
    Require(previousRng != nullptr, "combat RNG stream is absent");
    const auto previousDraws = previousRng->drawCount;
    const auto result = fixture.runtime.RunTick(nextTick);
    Require(static_cast<bool>(result) && result.rejectedTransactions == 0 && fixture.world.Tick() == nextTick,
        "real combat scheduler tick failed");
    Require(fixture.runtime.LastCreateAlgorithms().invocations.empty()
        && fixture.runtime.LastEventAlgorithms().invocations.empty()
        && fixture.runtime.LastCommandAlgorithms().invocations.empty()
        && fixture.runtime.LastDestroyAlgorithms().invocations.empty(),
        "unexpected non-tick stage ran during isolated combat acceptance");
    const auto& report = fixture.runtime.LastTickAlgorithms();
    Require(report.invocations.size() == 1 && report.invocations.front().target == combat,
        "isolated scheduler did not invoke exactly the actual combat mechanism");
    const auto& invocation = report.invocations.front();
    output << "ROUND9 COMMANDER KERNEL COMBAT TICK committed=" << static_cast<bool>(invocation)
        << " instructions=" << invocation.budget.instructionsConsumed
        << " budget=" << CombatPolicy(fixture).instructionBudget << '\n' << std::flush;
    Require(static_cast<bool>(invocation), "actual scheduled combat tick: " + invocation.message);
    const auto* current = fixture.runtime.Snapshot().Find(combat);
    Require(current && current->algorithmInitialized && !current->algorithmFault.isolated
        && current->lifecycle == kernel::MechanismLifecycleState::Active,
        "combat mechanism faulted or changed lifecycle after its output commit");
    const auto* currentRng = fixture.runtime.RngSnapshot().Find(kernel::StableRngStreamId("dillen.combat.random"));
    Require(currentRng && currentRng->drawCount > previousDraws, "real scheduler did not commit battle XP RNG advancement");
}

inline std::vector<Entity> CommandChain(const Fixture& fixture, Entity formation, Entity country)
{
    std::vector<Entity> chain;
    while (formation)
    {
        Require(chain.size() < 256 && std::find(chain.begin(), chain.end(), formation) == chain.end(),
            "cyclic or oversized real command chain");
        Require(fixture.Related(formation, "dillen.country.force_node", true) == std::vector<Entity>{country}
            && fixture.Related(formation, "dillen.rebel.force_node", true).empty(),
            "real command chain has inconsistent ownership");
        chain.push_back(formation);
        const auto parents = fixture.Related(formation, "dillen.force.parent");
        Require(parents.size() <= 1, "real formation has multiple parents");
        formation = parents.empty() ? Entity{} : parents.front();
    }
    return chain;
}

inline Entity AssignedCommander(const Fixture& fixture, Entity formation, Entity country)
{
    Entity selected;
    for (const auto node : CommandChain(fixture, formation, country))
    {
        const auto commanders = fixture.Related(node, "dillen.force.commander");
        if (commanders.size() > 1) return {};
        if (commanders.empty()) continue;
        const auto leader = commanders.front();
        if (fixture.Related(leader, "dillen.force.commander", true) != std::vector<Entity>{node}) return {};
        const auto& state = fixture.Field(leader, "dillen.commander.state", "values");
        for (const auto* key : {"skill", "max_skill", "rank", "experience"})
            if (!NativeWorldInspector::Member(&state, key)) return {};
        if (!selected) selected = leader;
    }
    return selected;
}

inline Entity FindFormation(const Fixture& fixture, Entity country, bool requireCommander, std::ostream& output)
{
    std::size_t divisions = 0, withoutCommander = 0, incompleteParts = 0, missingExperience = 0;
    for (const auto formation : fixture.Related(country, "dillen.country.force_node"))
    {
        if (fixture.Field(formation, "dillen.force.node", "kind") != Value("division")) continue;
        ++divisions;
        if (fixture.Related(formation, "dillen.country.force_node", true) != std::vector<Entity>{country}
            || !fixture.Related(formation, "dillen.rebel.force_node", true).empty()) continue;
        if (requireCommander && !AssignedCommander(fixture, formation, country))
        { ++withoutCommander; continue; }
        const auto children = fixture.Related(formation, "dillen.force.parent", true);
        bool complete = !children.empty(), uncapped = false;
        for (const auto child : children)
        {
            if (fixture.Field(child, "dillen.force.node", "kind") != Value("regiment")
                || fixture.Field(child, "dillen.force.military", "initialized") != Value(true))
            { complete = false; break; }
            const auto& strength = fixture.Field(child, "dillen.force.military", "strength");
            const auto& organisation = fixture.Field(child, "dillen.force.military", "organisation");
            if (!std::holds_alternative<double>(strength.data) || !std::holds_alternative<double>(organisation.data)
                || Decimal(strength) <= 0.0 || Decimal(organisation) <= 0.0)
            { complete = false; break; }
            const auto* experience = NativeWorldInspector::Member(
                &fixture.Field(child, "dillen.force.node", "values"), "experience");
            if (!experience || !std::holds_alternative<double>(experience->data) || Decimal(*experience) < 0.0)
            { ++missingExperience; complete = false; break; }
            uncapped = uncapped || UnitExperience(fixture, child) < 100.0;
        }
        if (complete && uncapped) return formation;
        if (!complete) ++incompleteParts;
    }
    output << "ROUND9 COMMANDER SELECTION country=" << country.value << " divisions=" << divisions
        << " no_complete_assigned_chain=" << withoutCommander << " incomplete_parts=" << incompleteParts
        << " missing_experience=" << missingExperience << '\n' << std::flush;
    return {};
}

}

inline void CheckRoundNineCommanderAcceptance(host::StandaloneSession& session,
    const RoundNineCommanderCompiler& compile, const kernel::AlgorithmExecutionPolicy& normalPolicy,
    std::ostream& output = std::cout)
{
    using namespace round9_commander_detail;
    Require(session.IsReady(), "requires a ready historical GUI session");
    Fixture fixture(session);
    const auto liveBefore = fixture.Save(session.Runtime());
    const auto original = fixture.Save();
    const auto compileGrowth = [&](const std::string& effect, const std::string& type) {
        return compile(effect, type, "dillen.commander.growth");
    };
    try
    {
        const auto combat = IsolateCombatScheduler(fixture, output);
        NativeWorldInspector inspector(session);
        auto actor = inspector.Country("CHI"), enemy = inspector.Country("CHC");
        Require(actor && enemy, "real CHI/CHC country identities are required");
        auto attacker = FindFormation(fixture, actor, true, output);
        if (!attacker)
        {
            std::swap(actor, enemy);
            attacker = FindFormation(fixture, actor, true, output);
        }
        const auto defender = FindFormation(fixture, enemy, false, output);
        Require(attacker && defender, "no eligible real CHI/CHC divisions with initialized parts and an assigned commander");
        const auto leader = AssignedCommander(fixture, attacker, actor);
        output << "ROUND9 COMMANDER REAL SAMPLE actor=" << actor.value << " attacker=" << attacker.value
            << " defender=" << defender.value << " assigned_chain_commander=" << leader.value << '\n' << std::flush;
        const auto refreshTechnology = compile("refresh_unit_technology_attributes = yes",
            "dillen.force.node", "game.technology.unit_attributes");
        const auto refreshPaid = compile("refresh_paid_unit_attributes = yes",
            "dillen.force.node", "game.technology.unit_attributes");
        std::vector<Entity> prepared;
        for (const auto formation : {attacker, defender})
        {
            const auto country = fixture.Related(formation, "dillen.country.force_node", true).front();
            const auto chain = CommandChain(fixture, formation, country);
            for (std::size_t index = 1; index < chain.size(); ++index)
            {
                std::vector<Entity> radios;
                for (const auto child : fixture.Related(chain[index], "dillen.force.parent", true))
                    if (fixture.Field(child, "dillen.force.node", "kind") == Value("regiment")) radios.push_back(child);
                if (radios.empty()) continue;
                const auto sourceOrder = [&](Entity part) {
                    const auto& history = fixture.Field(part, "dillen.source.initialization", "history");
                    const auto& parentHistory = fixture.Field(chain[index], "dillen.source.initialization", "history");
                    const auto& type = Member(Member(history, "fields"), "type");
                    Require(Member(history, "path") == Member(parentHistory, "path")
                        && Member(history, "digest") == Member(parentHistory, "digest")
                        && Member(type, "status") == Value("applied"), "HQ radio source identity is incomplete");
                    const auto line = Integer(Member(type, "line")), column = Integer(Member(type, "column"));
                    Require(line > 0 && column > 0, "HQ radio source order is absent");
                    return std::array<std::int64_t, 2>{line, column};
                };
                if (radios.size() > 1)
                {
                    std::sort(radios.begin(), radios.end(), [&](Entity left, Entity right) {
                        return sourceOrder(left) < sourceOrder(right);
                    });
                    Require(sourceOrder(radios[0]) != sourceOrder(radios[1]), "HQ radio source order is ambiguous");
                }
                const auto radio = radios.front();
                if (std::find(prepared.begin(), prepared.end(), radio) != prepared.end()) continue;
                const auto history = fixture.Field(radio, "dillen.source.initialization", "history");
                const auto strength = fixture.Field(radio, "dillen.force.military", "strength");
                const auto organisation = fixture.Field(radio, "dillen.force.military", "organisation");
                const auto originalValues = fixture.Field(radio, "dillen.force.node", "values");
                Accepted(Execute(fixture, refreshTechnology, radio, normalPolicy), "actual HQ technology projection", output);
                const auto& values = fixture.Field(radio, "dillen.force.node", "values");
                Require(NativeWorldInspector::Member(&values, "technology_components") != nullptr,
                    "actual HQ installed-component producer incomplete: unit=" + std::to_string(radio.value)
                    + " status=" + NativeWorldInspector::Text(NativeWorldInspector::Member(&values, "technology_component_status")));
                for (const auto* key : {"type", "historical_model", "experience", "is_reserve", "technology_components"})
                    if (const auto* before = NativeWorldInspector::Member(&originalValues, key))
                        Require(Member(values, key) == *before, std::string("HQ projection replaced source value: ") + key);
                Accepted(Execute(fixture, refreshPaid, radio, normalPolicy), "actual HQ installed attributes", output);
                Require(fixture.Field(radio, "dillen.force.military", "paid_attributes_ready") == Value(true),
                    "actual HQ attribute producer incomplete: unit=" + std::to_string(radio.value));
                Require(fixture.Field(radio, "dillen.source.initialization", "history") == history
                    && fixture.Field(radio, "dillen.force.military", "strength") == strength
                    && fixture.Field(radio, "dillen.force.military", "organisation") == organisation,
                    "HQ preparation changed history or healed current military state");
                prepared.push_back(radio);
            }
        }
        Require(fixture.world.Entities().FindByType(kernel::StableEntityTypeId("dillen.battle")).empty(),
            "isolated encounter requires a no-battle baseline; existing battles are not erased");
        Entity province;
        for (const auto candidate : fixture.Related(enemy, "dillen.country.controls_region"))
            if (fixture.Field(candidate, "dillen.map.geography", "is_sea") == Value(std::int64_t{0}))
            { province = candidate; break; }
        Require(static_cast<bool>(province), "real enemy-controlled land province missing");
        kernel::WorldTransaction placement;
        for (const auto formation : {attacker, defender})
        {
            fixture.Replace(placement, formation, "dillen.force.location", province);
            for (const auto leaf : fixture.Related(formation, "dillen.force.parent", true))
                fixture.Replace(placement, leaf, "dillen.force.location", province);
        }
        fixture.Apply(placement);
        auto encounterArguments = Arguments(fixture, attacker);
        for (const auto entity : {actor, defender, NativeWorldClockBinding().entity})
        {
            const auto* record = fixture.world.Entities().Find(entity);
            Require(record != nullptr, "encounter role identity missing");
            encounterArguments.roles.push_back(std::vector<kernel::MechanismReference>{{
                kernel::MechanismReferenceKind::Entity, record->type.value, entity.value}});
        }
        Accepted(fixture.runtime.ApplyContextProgram(kernel::StableContextProgramId("dillen.combat::land"),
            std::nullopt, encounterArguments, fixture.world.Tick(), normalPolicy), "real encounter command", output);
        const auto battles = fixture.world.Entities().FindByType(kernel::StableEntityTypeId("dillen.battle"));
        Require(battles.size() == 1, "encounter did not create one actual battle");
        const auto battle = battles.front();
        Require(fixture.Related(battle, "dillen.battle.attacker") == std::vector<Entity>{attacker}
            && fixture.Related(battle, "dillen.battle.defender") == std::vector<Entity>{defender},
            "actual battle participants differ from the command");
        const auto leaves = fixture.Related(attacker, "dillen.force.parent", true);
        const auto beforeTick = fixture.Save();
        const auto previousHours = Integer(fixture.Field(battle, "dillen.battle.state", "hours"));
        const auto previousLeader = Decimal(Member(fixture.Field(leader, "dillen.commander.state", "values"), "experience"));
        std::vector<double> previousUnitExperience;
        for (const auto leaf : leaves) previousUnitExperience.push_back(UnitExperience(fixture, leaf));
        ExecuteCombatStage(fixture, combat, output);
        Require(Integer(fixture.Field(battle, "dillen.battle.state", "hours")) == previousHours + 1,
            "actual combat tick did not progress battle hours");
        const auto& receipt = fixture.Field(attacker, "dillen.force.military", "experience_record");
        Require(Member(receipt, "status") == Value("applied") && Decimal(Member(receipt, "unit_gain")) > 0.0
            && Decimal(Member(receipt, "enemy_organisation")) > 0.0, "actual battle XP producer did not award a pulse");
        const auto pulseUnits = Integer(Member(receipt, "units"));
        const auto die = Integer(Member(receipt, "roll"));
        Require(die >= 1 && die <= 6, "battle XP die outside the declared range");
        Require(Decimal(Member(fixture.Field(leader, "dillen.commander.state", "values"), "experience")) > previousLeader,
            "actual assigned commander's experience did not grow");
        for (std::size_t index = 0; index < leaves.size(); ++index)
        {
            const double current = UnitExperience(fixture, leaves[index]);
            Require(current <= 100.0 && (previousUnitExperience[index] >= 100.0
                ? current == 100.0 : current > previousUnitExperience[index]), "actual regiment experience did not grow/cap");
        }
        const auto afterTick = fixture.Save();
        fixture.Load(beforeTick);
        ExecuteCombatStage(fixture, combat, output);
        Require(fixture.Save() == afterTick, "frozen combat stage diverged after save/reload, including RNG");
        const auto pulse = compileGrowth("advance_land_battle_experience = yes", "dillen.world.state");
        const auto duplicateRevision = fixture.world.Revision();
        const auto* beforeRng = fixture.runtime.RngSnapshot().Find(kernel::StableRngStreamId("dillen.combat.random"));
        Require(beforeRng != nullptr, "combat RNG stream is absent");
        const auto duplicateDraws = beforeRng->drawCount;
        const auto duplicate = Execute(fixture, pulse, NativeWorldClockBinding().entity, CombatPolicy(fixture));
        Accepted(duplicate, "same-hour XP pulse", output);
        const auto* afterRng = fixture.runtime.RngSnapshot().Find(kernel::StableRngStreamId("dillen.combat.random"));
        Require(duplicate.effects.commands.empty() && fixture.world.Revision() == duplicateRevision
            && afterRng && afterRng->drawCount == duplicateDraws,
            "same-hour XP pulse changed authoritative state or RNG");
        fixture.Load(beforeTick);
        const auto failing = compileGrowth("advance_land_battle_experience = yes initialize_world_commander_experience = no",
            "dillen.world.state");
        const auto rejected = Execute(fixture, failing, NativeWorldClockBinding().entity, CombatPolicy(fixture));
        Require(!rejected && rejected.effects.status != runtime::BytecodeTransactionStatus::InstructionBudgetExceeded
            && fixture.Save() == beforeTick, "late required-trigger rejection did not roll back XP/RNG atomically");
        fixture.Load(afterTick);
        kernel::WorldTransaction nextHour;
        const auto clock = NativeWorldClockBinding();
        const auto origin = Integer(fixture.Field(clock.entity, "dillen.world.clock", "origin_units"));
        Require(origin < std::numeric_limits<std::int64_t>::max(), "clock origin overflow");
        fixture.Set(nextHour, clock.entity, "dillen.world.clock", "origin_units", Value(origin + 1));
        fixture.Apply(nextHour);
        const auto nextBefore = fixture.Save();
        Accepted(Execute(fixture, pulse, clock.entity, CombatPolicy(fixture)), "next native clock unit XP pulse", output);
        Require(Integer(Member(fixture.Field(attacker, "dillen.force.military", "experience_record"), "units")) == pulseUnits + 1,
            "XP receipt did not advance with the native clock unit");
        const auto nextAfter = fixture.Save();
        fixture.Load(nextBefore);
        Accepted(Execute(fixture, pulse, clock.entity, CombatPolicy(fixture)), "next-unit reload continuation", output);
        Require(fixture.Save() == nextAfter, "next-unit pulse continuation diverged after reload");
        output << "ROUND9 COMMANDER BATTLE PULSE PASS real commander=" << leader.value << " attacker=" << attacker.value
            << " battle=" << battle.value << "; explicit isolated relocation, other mechanisms paused, real encounter and KernelRuntime tick;"
            << " same-hour suppression, atomic rollback and byte-identical continuation; not full-world gameplay acceptance.\n" << std::flush;

        fixture.Load(original);
        kernel::WorldTransaction thresholdSetup;
        auto leaderValues = std::get<Value::Object>(fixture.Field(leader, "dillen.commander.state", "values").data);
        leaderValues["experience"] = Value(60000.0);
        leaderValues["skill"] = Value(std::int64_t{9});
        leaderValues["max_skill"] = Value(std::int64_t{10});
        leaderValues["rank"] = Value(std::int64_t{1});
        fixture.Set(thresholdSetup, leader, "dillen.commander.state", "values", Value(std::move(leaderValues)));
        fixture.Apply(thresholdSetup);
        const auto thresholdBase = fixture.Save();
        const auto zero = compileGrowth("gain_commander_experience = 0.0", "dillen.commander");
        const auto gain = compileGrowth("gain_commander_experience = 3.0", "dillen.commander");
        const auto negative = compileGrowth("gain_commander_experience = -1.0", "dillen.commander");
        const auto boundary = [&] {
            Accepted(Execute(fixture, zero, leader, normalPolicy), "equal-threshold fixture", output);
            Require(Member(fixture.Field(leader, "dillen.commander.state", "values"), "skill") == Value(std::int64_t{9}),
                "equal threshold promoted the commander");
            Accepted(Execute(fixture, gain, leader, normalPolicy), "cross-threshold fixture", output);
            Require(Member(fixture.Field(leader, "dillen.commander.state", "values"), "skill") == Value(std::int64_t{10})
                && std::abs(Decimal(Member(fixture.Field(leader, "dillen.commander.state", "values"), "experience")) - 60003.6) < 0.011,
                "threshold multiplier/skill promotion mismatch");
            Accepted(Execute(fixture, gain, leader, normalPolicy), "skill-cap fixture", output);
            Require(Member(fixture.Field(leader, "dillen.commander.state", "values"), "skill") == Value(std::int64_t{10})
                && std::abs(Decimal(Member(fixture.Field(leader, "dillen.commander.state", "values"), "experience")) - 60004.6) < 0.011,
                "skill cap lost accumulated experience or allowed skill 11");
        };
        boundary();
        const auto capped = fixture.Save();
        Require(!Execute(fixture, negative, leader, normalPolicy) && fixture.Save() == capped,
            "negative commander gain changed state");
        fixture.Load(thresholdBase);
        boundary();
        Require(fixture.Save() == capped, "threshold/cap continuation changed after reload");

        const auto unitGain = compileGrowth("gain_unit_experience = 1.0", "dillen.force.node");
        const auto unitNegative = compileGrowth("gain_unit_experience = -1.0", "dillen.force.node");
        for (const auto* kind : {"regiment", "ship", "wing"})
        {
            fixture.Load(original);
            Entity selected;
            for (const auto unit : fixture.world.Entities().FindByType(kernel::StableEntityTypeId("dillen.force.node")))
                if (fixture.Field(unit, "dillen.force.node", "kind") == Value(kind)) { selected = unit; break; }
            Require(static_cast<bool>(selected), std::string("no real OOB leaf for shared consumer: ") + kind);
            kernel::WorldTransaction setup;
            auto values = std::get<Value::Object>(fixture.Field(selected, "dillen.force.node", "values").data);
            values["experience"] = Value(99.5);
            fixture.Set(setup, selected, "dillen.force.node", "values", Value(std::move(values)));
            fixture.Apply(setup);
            const auto before = fixture.Save();
            const auto strength = fixture.Field(selected, "dillen.force.military", "strength");
            const auto organisation = fixture.Field(selected, "dillen.force.military", "organisation");
            Accepted(Execute(fixture, unitGain, selected, normalPolicy), std::string(kind) + " shared consumer fixture", output);
            Require(UnitExperience(fixture, selected) == 100.0
                && fixture.Field(selected, "dillen.force.military", "strength") == strength
                && fixture.Field(selected, "dillen.force.military", "organisation") == organisation,
                "shared XP consumer failed cap or healed a leaf");
            const auto after = fixture.Save();
            Require(!Execute(fixture, unitNegative, selected, normalPolicy) && fixture.Save() == after,
                "negative leaf XP changed state");
            fixture.Load(before);
            Accepted(Execute(fixture, unitGain, selected, normalPolicy), std::string(kind) + " consumer reload fixture", output);
            Require(fixture.Save() == after, "leaf consumer save/reload continuation diverged");
        }
        output << "ROUND9 COMMANDER CONSUMERS PASS explicit threshold/cap and regiment/ship/wing fixtures;"
            << " sea/air battle eligibility and XP production are NOT claimed by consumer checks.\n" << std::flush;
    }
    catch (...)
    {
        Require(fixture.Save(session.Runtime()) == liveBefore, "failed isolated acceptance changed live-session bytes");
        throw;
    }
    Require(fixture.Save(session.Runtime()) == liveBefore, "isolated acceptance changed live-session bytes");
}

}
