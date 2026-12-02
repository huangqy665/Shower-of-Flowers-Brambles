#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "../native_world_inspector.hpp"
#include "../native_world_session.hpp"
#include "runtime_persistence.hpp"

namespace dillen::apps {

using RoundNineSeaAirCompiler = std::function<kernel::AlgorithmSemanticContextTransaction(
    const std::string&, const std::string&, const std::string&)>;

namespace round9_sea_air_detail {

using Value = kernel::MechanismValue;
using Entity = kernel::EntityId;
using Bytes = std::vector<std::uint8_t>;

inline void Require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error("round9 sea-air: " + message);
}

inline const Value& Member(const Value& object, const std::string& name)
{
    const auto* member = NativeWorldInspector::Member(&object, name);
    Require(member != nullptr, "missing real input: " + name);
    return *member;
}

inline double Decimal(const Value& value)
{
    return std::get<double>(value.data);
}

inline bool Near(double left, double right)
{
    return std::abs(left - right) <= 0.000001;
}

class Fixture
{
public:
    explicit Fixture(host::StandaloneSession& source)
        : session(source), world(source.World()), runtime(world, source.Catalog())
    {
        Load(Save(source.Runtime()));
    }

    Bytes Save(const runtime::KernelRuntime& source) const
    {
        Bytes bytes;
        const auto result = persistence.Save(source, bytes);
        Require(static_cast<bool>(result), result.message);
        return bytes;
    }

    Bytes Save() const { return Save(runtime); }

    void Load(const Bytes& bytes)
    {
        const auto result = persistence.Load(runtime, bytes);
        Require(static_cast<bool>(result), result.message);
    }

    const Value* Find(Entity entity, const std::string& component, const std::string& name) const
    {
        const auto type = kernel::StableComponentTypeId(component);
        const auto slot = session.Catalog().ResolveComponentFieldSlot(type, 1, name);
        const auto* record = world.Components().Find(entity, type);
        return slot && record ? &record->values.at(slot->value) : nullptr;
    }

    const Value& Field(Entity entity, const std::string& component, const std::string& name) const
    {
        const auto* value = Find(entity, component, name);
        Require(value != nullptr, "missing real field " + component + "." + name);
        return *value;
    }

    bool Is(Entity entity, const std::string& component, const std::string& name, const Value& expected) const
    {
        const auto* value = Find(entity, component, name);
        return value && *value == expected;
    }

    std::vector<Entity> Related(Entity entity, const std::string& name, bool incoming = false) const
    {
        const auto type = kernel::StableRelationTypeId(name);
        const auto& edges = incoming ? world.Relations().Incoming(type, entity) : world.Relations().Outgoing(type, entity);
        std::vector<Entity> result;
        for (const auto identity : edges)
        {
            const auto* edge = world.Relations().Find(identity);
            Require(edge != nullptr, "relation index has a missing edge");
            result.push_back(incoming ? edge->source : edge->target);
        }
        std::sort(result.begin(), result.end());
        return result;
    }

    runtime::SemanticEffectArguments Arguments(Entity subject, const std::vector<Entity>& roles = {}) const
    {
        runtime::SemanticEffectArguments arguments;
        const auto* entity = world.Entities().Find(subject);
        Require(entity != nullptr, "missing actual subject");
        arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            entity->type.value, subject.value, {}};
        for (const auto role : roles)
        {
            const auto* record = world.Entities().Find(role);
            Require(record != nullptr, "missing actual role");
            arguments.roles.push_back(std::vector<kernel::MechanismReference>{{
                kernel::MechanismReferenceKind::Entity, record->type.value, role.value}});
        }
        return arguments;
    }

    runtime::SemanticPredicateResult Eligible(const char* command, Entity subject,
        const std::vector<Entity>& roles, const kernel::AlgorithmExecutionPolicy& policy) const
    {
        return runtime.CheckContextProgram(kernel::StableContextProgramId(command), Arguments(subject, roles), policy);
    }

    runtime::SemanticTransactionResult Command(const char* command, Entity subject,
        const std::vector<Entity>& roles, const kernel::AlgorithmExecutionPolicy& policy)
    {
        return runtime.ApplyContextProgram(kernel::StableContextProgramId(command), std::nullopt,
            Arguments(subject, roles), world.Tick(), policy);
    }

    void Execute(const kernel::AlgorithmSemanticContextTransaction& program, Entity subject,
        const kernel::AlgorithmExecutionPolicy& policy)
    {
        auto arguments = Arguments(subject);
        for (const auto& role : program.effects.subject.roles)
        {
            if (role.schema.name == "world")
            {
                const auto clock = NativeWorldClockBinding().entity;
                const auto* record = world.Entities().Find(clock);
                Require(record != nullptr, "world clock entity missing");
                arguments.roles.push_back(std::vector<kernel::MechanismReference>{{
                    kernel::MechanismReferenceKind::Entity, record->type.value, clock.value}});
            }
            else arguments.roles.push_back(std::nullopt);
        }
        const auto result = runtime.ApplySemanticTransaction(program, arguments, world.Tick(), policy);
        Require(static_cast<bool>(result), result.effects.message.empty() ? result.precondition.message : result.effects.message);
    }

    void Advance()
    {
        std::uint64_t completed = 0;
        std::string message;
        Require(host::AdvanceWorldClock(runtime, NativeWorldClockBinding(), 1, completed, message)
            && completed == 1, message);
        for (const auto& invocation : runtime.LastTickAlgorithms().invocations)
            Require(static_cast<bool>(invocation), invocation.message + " source_line="
                + std::to_string(invocation.sourceSpan.begin.line));
    }

    double Stock(Entity province, const std::string& resource) const
    {
        Require(Is(province, "dillen.supply.province", "alias_initialized", Value(true))
            && Is(province, "dillen.supply.province", "pool_known", Value(true)), "source pool is explicitly unavailable");
        if (Is(province, "dillen.supply.province", "capital_alias", Value(true)))
        {
            const auto owner = Entity{std::get<kernel::MechanismReference>(
                Field(province, "dillen.supply.province", "pool_country").data).value};
            return Decimal(Member(Field(owner, "dillen.country.stockpiles", "amounts"), resource));
        }
        Require(Is(province, "dillen.supply.province", "capital_alias", Value(false)), "pool alias state unavailable");
        return Decimal(Member(Field(province, "dillen.supply.province", "amounts"), resource));
    }

    host::StandaloneSession& session;
    world::AuthoritativeWorld world;
    runtime::KernelRuntime runtime;
    persistence::RuntimePersistenceService persistence;
};

inline void Committed(const runtime::SemanticTransactionResult& result)
{
    Require(static_cast<bool>(result), result.effects.message.empty() ? result.precondition.message : result.effects.message);
}

}

inline void CheckRoundNineAirSupplyCycle(host::StandaloneSession& session,
    const RoundNineSeaAirCompiler& compile, const kernel::AlgorithmExecutionPolicy& policy,
    std::ostream& output = std::cout)
{
    using namespace round9_sea_air_detail;
    Require(session.IsReady(), "air supply requires a ready authoritative session");
    Fixture fixture(session);
    const auto liveBefore = fixture.Save(session.Runtime());
    const auto advanceSupply = compile("advance_one = yes", "dillen.force.node", "game.force.air_supply");
    const auto clock = NativeWorldClockBinding().entity;
    Entity carrier, actor, departure, destination;
    std::string rejection;
    for (const auto candidate : fixture.world.Entities().FindByType(kernel::StableEntityTypeId("dillen.force.node")))
    {
        if (!fixture.Is(candidate, "dillen.force.node", "kind", Value(std::string("air")))
            || !fixture.Is(candidate, "dillen.force.transport", "capacity_ready", Value(true))
            || Decimal(fixture.Field(candidate, "dillen.force.transport", "effective_capacity")) <= 0.0) continue;
        const auto owners = fixture.Related(candidate, "dillen.country.force_node", true);
        const auto bases = fixture.Related(candidate, "dillen.force.base");
        if (owners.size() != 1 || bases.size() != 1
            || fixture.Related(candidate, "dillen.force.location") != bases) continue;
        for (const auto province : fixture.Related(owners.front(), "dillen.country.controls_region"))
        {
            if (province == bases.front()) continue;
            const auto* levels = fixture.Find(province, "dillen.map.buildings", "levels");
            const auto* airfield = levels ? NativeWorldInspector::Member(levels, "air_base") : nullptr;
            if (!airfield || std::get<std::int64_t>(airfield->data) <= 0) continue;
            const auto eligibility = fixture.Eligible("dillen.force.air_supply::start", candidate,
                {owners.front(), province, clock}, policy);
            if (eligibility.outcome != kernel::AlgorithmSemanticPredicateOutcome::Match)
            {
                rejection = eligibility.message;
                continue;
            }
            const auto demand = [&](const std::string& resource) {
                return Decimal(Member(fixture.Field(province, "dillen.supply.province", "request"), resource))
                    - Decimal(Member(fixture.Field(province, "dillen.supply.province", "used"), resource));
            };
            if (!((demand("supplies") > 0.0 && fixture.Stock(bases.front(), "supplies") > 0.0)
                || (demand("fuel") > 0.0 && fixture.Stock(bases.front(), "fuel") > 0.0))) continue;
            carrier = candidate;
            actor = owners.front();
            departure = bases.front();
            destination = province;
            break;
        }
        if (carrier) break;
    }
    Require(static_cast<bool>(carrier), "BLOCKED: no real ready air-supply carrier, source stock and current unmet target demand; "
        + rejection + "; no test-created stock/readiness substituted");
    output << "ROUND9 AIR SUPPLY BEGIN real inputs carrier=" << carrier.value
        << " origin=" << departure.value << " target=" << destination.value << '\n' << std::flush;
    const auto supplyBefore = fixture.Stock(departure, "supplies");
    const auto fuelBefore = fixture.Stock(departure, "fuel");
    Committed(fixture.Command("dillen.force.air_supply::start", carrier, {actor, destination, clock}, policy));
    const auto loadedSupplies = Decimal(fixture.Field(carrier, "dillen.force.air_supply", "supplies"));
    const auto loadedFuel = Decimal(fixture.Field(carrier, "dillen.force.air_supply", "fuel"));
    Require(loadedSupplies + loadedFuel > 0.0
        && Near(supplyBefore - fixture.Stock(departure, "supplies"), loadedSupplies)
        && Near(fuelBefore - fixture.Stock(departure, "fuel"), loadedFuel), "payload did not debit the authoritative source once");
    const auto loaded = fixture.Save();
    Require(!fixture.Command("dillen.force.air_supply::start", carrier, {actor, destination, clock}, policy)
        && fixture.Save() == loaded, "repeated start overwrote loaded cargo");
    Require(!fixture.Command("dillen.force.air_supply::cancel_wait", carrier, {actor, destination, clock}, policy)
        && fixture.Save() == loaded, "empty-wait cancellation discarded loaded cargo");
    Committed(fixture.Command("dillen.force.movement::halt", carrier, {actor}, policy));
    fixture.Advance();
    Require(fixture.Is(carrier, "dillen.force.air_supply", "phase", Value(std::string("suspended")))
        && Near(Decimal(fixture.Field(carrier, "dillen.force.air_supply", "supplies")), loadedSupplies)
        && Near(Decimal(fixture.Field(carrier, "dillen.force.air_supply", "fuel")), loadedFuel)
        && std::get<Value::Object>(fixture.Field(carrier, "dillen.force.air_supply", "delivered").data).empty(),
        "halt delivered or discarded the payload");
    const auto sourceBeforeResume = std::vector<double>{fixture.Stock(departure, "supplies"), fixture.Stock(departure, "fuel")};
    Committed(fixture.Command("dillen.force.air_supply::resume", carrier, {actor, destination, clock}, policy));
    Require(Near(sourceBeforeResume[0], fixture.Stock(departure, "supplies"))
        && Near(sourceBeforeResume[1], fixture.Stock(departure, "fuel")), "resume debited the source again");
    fixture.Execute(advanceSupply, carrier, policy);
    const auto inFlight = fixture.Save();
    fixture.Load(inFlight);
    Require(fixture.Save() == inFlight, "air payload did not reload byte-identically");
    std::uint64_t elapsed = 0;
    bool delivered = false;
    while (elapsed < 96 && !fixture.Is(carrier, "dillen.force.air_supply", "phase", Value(std::string("completed"))))
    {
        fixture.Advance();
        ++elapsed;
        if (!delivered && fixture.Is(carrier, "dillen.force.air_supply", "phase", Value(std::string("returning"))))
        {
            const auto& receipt = fixture.Field(carrier, "dillen.force.air_supply", "delivered");
            Require(Near(Decimal(Member(receipt, "supplies")), loadedSupplies)
                && Near(Decimal(Member(receipt, "fuel")), loadedFuel)
                && fixture.Related(carrier, "dillen.force.location") == std::vector<Entity>{destination}
                && fixture.Related(carrier, "dillen.force.base") == std::vector<Entity>{departure}
                && fixture.Is(carrier, "dillen.force.air_supply", "supplies", Value(0.0))
                && fixture.Is(carrier, "dillen.force.air_supply", "fuel", Value(0.0)), "delivery receipt/position/cargo mismatch");
            const auto atDelivery = fixture.Save();
            fixture.Execute(advanceSupply, carrier, policy);
            Require(fixture.Save() == atDelivery, "same-hour delivery credited stock twice");
            delivered = true;
        }
    }
    Require(delivered && fixture.Is(carrier, "dillen.force.air_supply", "active", Value(false))
        && fixture.Is(carrier, "dillen.force.air_supply", "phase", Value(std::string("completed")))
        && fixture.Related(carrier, "dillen.force.location") == std::vector<Entity>{departure}
        && fixture.Related(carrier, "dillen.force.base") == std::vector<Entity>{departure},
        "air supply did not deliver and physically return within the bounded acceptance horizon");
    const auto completed = fixture.Save();
    fixture.Load(inFlight);
    for (std::uint64_t hour = 0; hour < elapsed; ++hour) fixture.Advance();
    Require(fixture.Save() == completed, "identical air-supply continuation diverged after reload");
    Require(fixture.Save(session.Runtime()) == liveBefore, "air-supply acceptance altered the GUI world");
    output << "ROUND9 AIR SUPPLY PASS real pools/held payload, halt/resume without reload, once-only delivery, routed return, save continuation;"
        << " NOT non-airfield supply, intercepted payload destruction, troop airlift or whole-world gameplay acceptance\n" << std::flush;
}

inline void CheckRoundNineSeaAirAcceptance(host::StandaloneSession& session,
    const RoundNineSeaAirCompiler& compile, const kernel::AlgorithmExecutionPolicy& policy,
    std::ostream& output = std::cout)
{
    using namespace round9_sea_air_detail;
    Require(session.IsReady(), "air encounter requires a ready authoritative session");
    Fixture fixture(session);
    const auto liveBefore = fixture.Save(session.Runtime());
    const auto advanceAir = compile("advance_air_all = yes", "dillen.world.state", "game.force.sea_air_combat");
    const auto clock = NativeWorldClockBinding().entity;
    Entity attacker, defender, actor;
    std::string rejection;
    const auto& forces = fixture.world.Entities().FindByType(kernel::StableEntityTypeId("dillen.force.node"));
    for (const auto candidate : forces)
    {
        if (!fixture.Is(candidate, "dillen.force.node", "kind", Value(std::string("air")))
            || !fixture.Is(candidate, "dillen.force.movement", "status", Value(std::string("moving")))) continue;
        const auto owners = fixture.Related(candidate, "dillen.country.force_node", true);
        const auto position = fixture.Related(candidate, "dillen.force.location");
        if (owners.size() != 1 || position.size() != 1) continue;
        for (const auto enemy : fixture.Related(position.front(), "dillen.force.location", true))
        {
            if (enemy == candidate || !fixture.Is(enemy, "dillen.force.node", "kind", Value(std::string("air")))) continue;
            const auto eligible = fixture.Eligible("dillen.force.sea_air_combat::air", candidate, {owners.front(), enemy, clock}, policy);
            if (eligible.outcome != kernel::AlgorithmSemanticPredicateOutcome::Match)
            {
                rejection = eligible.message;
                continue;
            }
            attacker = candidate;
            defender = enemy;
            actor = owners.front();
            break;
        }
        if (attacker) break;
    }
    Require(static_cast<bool>(attacker), "BLOCKED: no actually hostile colocated airborne formations with complete current sources; "
        + rejection + "; no forged weather, traits, profiles, strength or movement used");
    output << "ROUND9 AIR ENCOUNTER BEGIN actual attacker=" << attacker.value << " defender=" << defender.value << '\n' << std::flush;
    const auto before = fixture.Save();
    Committed(fixture.Command("dillen.force.sea_air_combat::air", attacker, {actor, defender, clock}, policy));
    const auto battles = fixture.Related(attacker, "dillen.battle.member", true);
    Require(battles.size() == 1 && fixture.Related(defender, "dillen.battle.member", true) == battles,
        "encounter did not use the shared authoritative battle membership");
    const auto battle = battles.front();
    Require(fixture.Is(battle, "dillen.battle.state", "status", Value(std::string("sea_air_active"))),
        "air encounter entered the land manager's active state");
    const auto admitted = fixture.Save();
    Require(!fixture.Command("dillen.force.sea_air_combat::air", attacker, {actor, defender, clock}, policy)
        && fixture.Save() == admitted, "duplicate encounter allocated another battle");
    fixture.Load(admitted);
    Require(fixture.Save() == admitted, "active encounter did not reload byte-identically");
    std::uint64_t elapsed = 0;
    while (elapsed < 96 && !fixture.Is(battle, "dillen.battle.state", "status", Value(std::string("sea_air_complete"))))
    {
        fixture.Advance();
        ++elapsed;
        Require(!fixture.Is(battle, "dillen.battle.sea_air", "reason", Value(std::string("awaiting_current_combat_inputs"))),
            "BLOCKED: actual current combat profile producer is missing/stale");
        Require(!fixture.Is(battle, "dillen.battle.sea_air", "phase", Value(std::string("awaiting_record"))),
            "BLOCKED: shared history/XP sink did not acknowledge the actual frame");
        Require(std::get<std::int64_t>(fixture.Field(battle, "dillen.battle.sea_air", "last_units").data) >= 0,
            "hourly air frame did not execute");
    }
    Require(fixture.Is(battle, "dillen.battle.state", "status", Value(std::string("sea_air_complete")))
        && fixture.Related(battle, "dillen.battle.member").empty(), "real air battle failed to terminate/release its actual participants");
    Require(std::get<std::int64_t>(fixture.Field(battle, "dillen.battle.resolution", "record_started_units").data) >= 0
        && std::get<std::int64_t>(fixture.Field(battle, "dillen.battle.resolution", "record_completed_units").data) >= 0,
        "battle ended without shared historical recording");
    const auto totalLoss = Decimal(fixture.Field(battle, "dillen.battle.resolution", "attacker_actual_loss"))
        + Decimal(fixture.Field(battle, "dillen.battle.resolution", "defender_actual_loss"));
    Require(totalLoss > 0.0, "scenario did not exercise actual damage; not accepted as battle completion");
    for (const auto& side : {std::pair<Entity, const char*>{attacker, "attacker_lost"}, {defender, "defender_lost"}})
    {
        if (!fixture.Is(battle, "dillen.battle.state", side.second, Value(true))
            || fixture.Related(side.first, "dillen.force.parent", true).empty()) continue;
        Require(fixture.Is(side.first, "dillen.force.sea_air_mission", "enabled", Value(true))
            && (fixture.Is(side.first, "dillen.force.sea_air_mission", "phase", Value(std::string("returning")))
                || fixture.Is(side.first, "dillen.force.sea_air_mission", "phase", Value(std::string("return_wait")))),
            "surviving defeated air formation has no real-base return lifecycle");
    }
    const auto completed = fixture.Save();
    fixture.Execute(advanceAir, clock, policy);
    Require(fixture.Save() == completed, "completed air battle fired again");
    fixture.Load(admitted);
    for (std::uint64_t hour = 0; hour < elapsed; ++hour) fixture.Advance();
    Require(fixture.Save() == completed, "battle/RNG/history continuation diverged after reload");
    fixture.Load(before);
    Require(fixture.Save(session.Runtime()) == liveBefore, "air acceptance altered the GUI world");
    output << "ROUND9 AIR ENCOUNTER PASS actual admission/targets, two-sided hourly damage, shared history, loss termination, return request and reload;"
        << " NOT naval encounter, complete bombing, intercepted supply cargo, or whole-world gameplay acceptance\n" << std::flush;
}

}
