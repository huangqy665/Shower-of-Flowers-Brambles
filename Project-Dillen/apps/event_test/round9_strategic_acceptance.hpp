#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "../native_world_inspector.hpp"
#include "../native_world_session.hpp"
#include "runtime_persistence.hpp"

namespace dillen::apps {
namespace round9_strategic_detail {

using Value = kernel::MechanismValue;
using Entity = kernel::EntityId;
using Bytes = std::vector<std::uint8_t>;

inline void Require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error("round9 strategic: " + message);
}

inline Value Reference(Entity entity, const char* type)
{
    return Value(kernel::MechanismReference{kernel::MechanismReferenceKind::Entity,
        kernel::StableEntityTypeId(type).value, entity.value});
}

inline const Value& Member(const Value& object, const std::string& name)
{
    const auto* value = NativeWorldInspector::Member(&object, name);
    Require(value != nullptr, "missing result key " + name);
    return *value;
}

class Fixture
{
public:
    explicit Fixture(host::StandaloneSession& session)
        : session(session), world(session.World()), runtime(world, session.Catalog()) { Load(Save(session.Runtime())); }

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
    const Value& Field(Entity entity, const std::string& component, const std::string& name) const
    {
        const auto type = kernel::StableComponentTypeId(component);
        const auto slot = session.Catalog().ResolveComponentFieldSlot(type, 1, name);
        const auto* record = world.Components().Find(entity, type);
        Require(record && slot, "missing field " + component + "." + name);
        return record->values.at(slot->value);
    }
    void Set(kernel::WorldTransaction& transaction, Entity entity, const std::string& component,
        const std::string& name, Value value) const
    {
        const auto type = kernel::StableComponentTypeId(component);
        const auto slot = session.Catalog().ResolveComponentFieldSlot(type, 1, name);
        Require(slot.has_value(), "missing schema " + component + "." + name);
        transaction.commands.push_back(kernel::WorldCommand::SetComponentField(entity, type, *slot, std::move(value)));
    }
    void Apply(const kernel::WorldTransaction& transaction)
    {
        Require(static_cast<bool>(runtime.ApplyImmediate(transaction, world.Tick())), "isolated fixture setup rejected");
    }
    runtime::SemanticTransactionResult Execute(const kernel::AlgorithmSemanticContextTransaction& program,
        Entity country, const kernel::AlgorithmExecutionPolicy& policy)
    {
        runtime::SemanticEffectArguments arguments;
        arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            kernel::StableEntityTypeId("dillen.country").value, country.value, {}};
        for (const auto& role : program.effects.subject.roles)
        {
            if (role.schema.name == "world") arguments.roles.push_back(std::vector<kernel::MechanismReference>{
                {kernel::MechanismReferenceKind::Entity, kernel::StableEntityTypeId("dillen.world.state").value,
                    NativeWorldClockBinding().entity.value}});
            else arguments.roles.push_back(std::nullopt);
        }
        return runtime.ApplySemanticTransaction(program, arguments, world.Tick(), policy);
    }

    host::StandaloneSession& session;
    world::AuthoritativeWorld world;
    runtime::KernelRuntime runtime;
    persistence::RuntimePersistenceService persistence;
};

}

inline void CheckRoundNineStrategicAcceptance(host::StandaloneSession& session,
    const std::function<kernel::AlgorithmSemanticContextTransaction(const std::string&, const std::string&, const std::string&)>& compile,
    const kernel::AlgorithmExecutionPolicy& policy, std::ostream& output = std::cout)
{
    using namespace round9_strategic_detail;
    Require(session.IsReady(), "requires an existing ready session");
    Fixture fixture(session);
    const auto live = fixture.Save(session.Runtime());
    try
    {
        const auto record = compile("record_strategic_event = yes", "dillen.country", "game.force.strategic");
        const auto refresh = compile("refresh_strategic_statistics = yes", "dillen.country", "game.force.strategic");
        const auto escorts = compile("refresh_convoy_escort_requirements = yes", "dillen.country", "dillen.country.convoys.commands");
        const auto settle = compile("apply_convoy_settlement = yes", "dillen.country", "dillen.country.convoys.commands");
        NativeWorldInspector inspector(session);
        const auto country = inspector.Country("CHI"), enemy = inspector.Country("CHC");
        Require(country && enemy, "requires actual CHI/CHC identities and their declared war");
        Entity sea;
        for (const auto province : inspector.Entities("dillen.map.region"))
            if (fixture.Field(province, "dillen.map.geography", "is_sea") == Value(std::int64_t{1})) { sea = province; break; }
        Require(static_cast<bool>(sea), "real sea province missing");
        const auto clock = NativeWorldClockBinding();
        host::WorldClockReading reading;
        std::string message;
        Require(host::ReadWorldClock(session.Runtime(), clock, reading, message), message);
        const auto* definition = session.StaticDefinitions().Find(reading.calendar);
        Require(definition != nullptr, "calendar missing");
        kernel::FixedCalendar calendar;
        calendar.unitsPerDay = static_cast<std::uint64_t>(std::get<std::int64_t>(definition->fields.at(clock.unitsPerDayField).data));
        calendar.unitsPerTick = static_cast<std::uint64_t>(std::get<std::int64_t>(definition->fields.at(clock.unitsPerTickField).data));
        for (const auto& length : std::get<Value::List>(definition->fields.at(clock.monthLengthsField).data))
            calendar.monthLengths.push_back(static_cast<std::uint64_t>(std::get<std::int64_t>(length.data)));
        std::uint64_t encoded = 0;
        Require(calendar.Encode(reading.date, encoded, message) && calendar.unitsPerDay > 0, message);
        const auto now = static_cast<std::int64_t>(encoded), day = static_cast<std::int64_t>(calendar.unitsPerDay);
        Require(now >= 7 * day, "fixture needs a clock with seven days of representable history");
        const auto field = [&](const std::string& component, const std::string& name) -> const Value& {
            return fixture.Field(country, component, name);
        };
        const auto write = [&](const std::string& component, const std::string& name, Value value) {
            kernel::WorldTransaction transaction;
            fixture.Set(transaction, country, component, name, std::move(value));
            fixture.Apply(transaction);
        };
        const auto time = [&](std::int64_t units) {
            kernel::WorldTransaction transaction;
            fixture.Set(transaction, clock.entity, "dillen.world.clock", "origin_units", Value(units));
            fixture.Set(transaction, clock.entity, "dillen.world.clock", "origin_tick", Value(static_cast<std::int64_t>(fixture.world.Tick())));
            fixture.Apply(transaction);
        };
        const auto run = [&](const auto& program, const std::string& name) {
            const auto result = fixture.Execute(program, country, policy);
            output << "ROUND9 STRATEGIC COST " << name << " budget=" << policy.instructionBudget
                << " instructions=" << result.budget.instructionsConsumed << " elapsed_us=" << result.budget.elapsedMicroseconds
                << " committed=" << static_cast<bool>(result) << '\n' << std::flush;
            Require(static_cast<bool>(result), name + ": " + result.precondition.message + result.effects.message);
            return result;
        };
        const auto reject = [&](const auto& program, const std::string& name) {
            const auto before = fixture.Save();
            const auto result = fixture.Execute(program, country, policy);
            Require(!result && result.budget.status != runtime::AlgorithmBudgetStatus::InstructionBudgetExceeded
                && fixture.Save() == before, name + ": expected non-budget rejection with byte-exact rollback");
        };
        const auto replay = [&](const auto& program, const std::string& name) {
            const auto before = fixture.Save();
            run(program, name);
            const auto after = fixture.Save();
            fixture.Load(after);
            Require(fixture.Save() == after, name + ": save/reload changed bytes");
            fixture.Load(before);
            run(program, name + "/replay");
            Require(fixture.Save() == after, name + ": replay changed world/queues/RNG");
        };
        kernel::WorldTransaction setup;
        auto political = std::get<Value::Object>(field("dillen.country.political_values", "values").data);
        for (const auto* key : {"strat_convoy_impact", "strat_allies_impact", "strat_bomb_impact"}) political.erase(key);
        fixture.Set(setup, country, "dillen.country.political_values", "values", Value(political));
        for (const auto* name : {"events_initialized", "sources_complete"}) fixture.Set(setup, country, "dillen.country.strategic", name, Value(false));
        fixture.Set(setup, country, "dillen.country.strategic", "events", Value(Value::List{}));
        fixture.Set(setup, country, "dillen.country.strategic", "pending_event", Value(Value::Object{}));
        fixture.Set(setup, country, "dillen.country.strategic", "last_event", Value(Value::Object{}));
        fixture.Set(setup, country, "dillen.country.strategic", "last_sequence", Value(std::int64_t{0}));
        fixture.Set(setup, country, "dillen.country.strategic", "published_units", Value(std::int64_t{-1}));
        fixture.Set(setup, country, "dillen.country.strategic", "covered_through_units", Value(std::int64_t{-1}));
        const auto forceType = kernel::StableEntityTypeId("dillen.force.node");
        const auto forceDefinition = kernel::StableEntityDefinitionId(forceType, "dillen.force.runtime_node");
        std::uint64_t ordinal = 9500000;
        const auto create = [&](const char* kind) {
            while (fixture.world.Entities().Find(kernel::StableEntityId(forceDefinition, ordinal))) ++ordinal;
            const auto entity = kernel::StableEntityId(forceDefinition, ordinal++);
            setup.commands.push_back(kernel::WorldCommand::InstantiateEntity(forceDefinition, ordinal - 1));
            fixture.Set(setup, entity, "dillen.force.node", "kind", Value(kind));
            fixture.Set(setup, entity, "dillen.force.military", "initialized", Value(true));
            fixture.Set(setup, entity, "dillen.force.military", "strength", Value(1.0));
            setup.commands.push_back(kernel::WorldCommand::AddRelation(kernel::StableRelationTypeId("dillen.country.force_node"), enemy, entity));
            setup.commands.push_back(kernel::WorldCommand::AddRelation(kernel::StableRelationTypeId("dillen.force.location"), entity, sea));
            return entity;
        };
        const auto raider = create("navy"), ship = create("ship");
        setup.commands.push_back(kernel::WorldCommand::AddRelation(kernel::StableRelationTypeId("dillen.force.parent"), ship, raider));
        const auto route = [&](std::int64_t identity, std::int64_t ships, std::int64_t escortCount, std::int64_t required) {
            return Value(Value::Object{{"id", Value(identity)}, {"ships", Value(ships)}, {"escorts", Value(escortCount)},
                {"required_ships", Value(required)}, {"created_units", Value(now)},
                {"sea_path", Value(Value::List{Reference(sea, "dillen.map.region")})},
                {"fixture_provenance", Value("explicit allocated-count snapshot; not an automatic route producer")}});
        };
        const Value routes(Value::List{route(1, 4, 2, 8), route(2, 12, 5, 12)});
        fixture.Set(setup, country, "dillen.country.convoys", "routes", routes);
        fixture.Set(setup, country, "dillen.country.convoys", "settlement_ready", Value(false));
        fixture.Set(setup, country, "dillen.country.convoys", "last_settlement_sequence", Value(std::int64_t{0}));
        fixture.Set(setup, country, "dillen.country.convoys", "last_settlement", Value(Value::Object{}));
        fixture.Apply(setup);
        const auto base = fixture.Save();
        const auto freeShips = field("dillen.country.production", "convoys"), freeEscorts = field("dillen.country.production", "escorts");
        const auto nationalStock = field("dillen.country.stockpiles", "amounts");
        output << "ROUND9 STRATEGIC BEGIN isolated explicit input/route fixtures; no chance/escort efficiency defaults; policy="
            << policy.instructionBudget << "; NOT world producer or full strategic warfare acceptance\n" << std::flush;
        reject(refresh, "uninitialized source is not zero impact");
        write("dillen.country.strategic", "events_initialized", Value(true));
        const std::array<Value, 4> events{{
            Value(Value::Object{{"sequence", Value(std::int64_t{1})}, {"units", Value(now - 7 * day)}, {"channel", Value("convoy")}, {"amount", Value(1.5)}, {"source", Value("isolated_verified_event_fixture")}}),
            Value(Value::Object{{"sequence", Value(std::int64_t{2})}, {"units", Value(now - 7 * day)}, {"channel", Value("convoy")}, {"amount", Value(1.5)}, {"source", Value("isolated_verified_event_fixture")}}),
            Value(Value::Object{{"sequence", Value(std::int64_t{3})}, {"units", Value(now - day)}, {"channel", Value("allies")}, {"amount", Value(-3.0)}, {"source", Value("isolated_verified_event_fixture")}}),
            Value(Value::Object{{"sequence", Value(std::int64_t{4})}, {"units", Value(now)}, {"channel", Value("bomb")}, {"amount", Value(0.25)}, {"source", Value("isolated_verified_event_fixture")}})}};
        for (const auto& event : events)
        {
            write("dillen.country.strategic", "pending_event", event);
            run(record, "record ordered event");
        }
        const auto recorded = fixture.Save();
        const auto revision = fixture.world.Revision();
        Require(run(record, "duplicate last event").effects.commands.empty() && fixture.world.Revision() == revision,
            "duplicate event changed ledger");
        auto conflicting = std::get<Value::Object>(events.back().data);
        conflicting["amount"] = Value(0.5);
        write("dillen.country.strategic", "pending_event", Value(conflicting));
        reject(record, "conflicting duplicate");
        fixture.Load(recorded);
        conflicting["sequence"] = Value(std::int64_t{5});
        conflicting["units"] = Value(now + 1);
        write("dillen.country.strategic", "pending_event", Value(conflicting));
        reject(record, "future event timestamp");
        fixture.Load(recorded);
        reject(refresh, "missing producer coverage");
        write("dillen.country.strategic", "sources_complete", Value(true));
        write("dillen.country.strategic", "covered_through_units", Value(now));
        replay(refresh, "exact seven-day boundary retained");
        Require(Member(field("dillen.country.political_values", "values"), "strat_convoy_impact") == Value(2.0)
            && Member(field("dillen.country.political_values", "values"), "strat_allies_impact") == Value(-2.0)
            && Member(field("dillen.country.political_values", "values"), "strat_bomb_impact") == Value(0.25), "independent signed clamp mismatch");
        const auto published = fixture.Save();
        auto limited = policy;
        limited.instructionBudget = 1;
        Require(!fixture.Execute(refresh, country, limited) && fixture.Save() == published, "budget failure leaked writes");
        time(now + 1);
        reject(refresh, "stale coverage watermark");
        write("dillen.country.strategic", "covered_through_units", Value(now + 1));
        replay(refresh, "older than seven days expires");
        Require(Member(field("dillen.country.political_values", "values"), "strat_convoy_impact") == Value(0.0)
            && std::get<Value::List>(field("dillen.country.strategic", "events").data).size() == 2,
            "expired convoy events still contribute");
        Require(run(record, "last event duplicate after pruning").effects.commands.empty(), "pruning forgot event deduplication watermark");
        auto remainingPolitical = std::get<Value::Object>(field("dillen.country.political_values", "values").data);
        for (const auto* key : {"strat_convoy_impact", "strat_allies_impact", "strat_bomb_impact"}) remainingPolitical.erase(key);
        Require(remainingPolitical == political, "statistics changed unrelated values or invented aircraft counts");
        fixture.Load(base);
        for (const auto age : {0, 2, 3, 6, 7, 14, 15})
        {
            time(now + age * day);
            replay(escorts, "escort age " + std::to_string(age));
            const auto calculated = std::get<Value::List>(field("dillen.country.convoys", "routes").data);
            const auto bonus = age <= 2 ? 5 : age < 7 ? 3 : age < 15 ? 1 : 0;
            Require(Member(calculated[0], "required_escorts") == Value(static_cast<std::int64_t>(6 + bonus))
                && Member(calculated[1], "required_escorts") == Value(static_cast<std::int64_t>(11 + bonus)), "escort formula/age boundary mismatch");
            const auto beforeRepeat = field("dillen.country.convoys", "routes");
            run(escorts, "same-time escort update");
            Require(field("dillen.country.convoys", "routes") == beforeRepeat, "duplicate update changed requirements");
            for (std::size_t index = 0; index < calculated.size(); ++index)
            {
                auto actual = std::get<Value::Object>(std::get<Value::List>(field("dillen.country.convoys", "routes").data)[index].data);
                actual.erase("required_escorts"); actual.erase("escort_requirements_units");
                Require(Value(actual) == std::get<Value::List>(routes.data)[index], "escort requirement altered allocated inventory or route metadata");
            }
        }
        fixture.Load(base);
        kernel::WorldTransaction peace;
        for (const auto* relationName : {"dillen.war.attacker", "dillen.war.defender"})
            for (const auto relation : fixture.world.Relations().Incoming(kernel::StableRelationTypeId(relationName), country))
                peace.commands.push_back(kernel::WorldCommand::RemoveRelation(relation));
        Require(!peace.commands.empty(), "fixture has no actual declared war");
        fixture.Apply(peace);
        run(escorts, "peace requires no escorts");
        for (const auto& entry : std::get<Value::List>(field("dillen.country.convoys", "routes").data))
            Require(Member(entry, "required_escorts") == Value(std::int64_t{0}), "peace escort requirement not zero");
        fixture.Load(base);
        Value::Object settlement{{"sequence", Value(std::int64_t{1})}, {"units", Value(now)}, {"state", Value("committed")},
            {"route_id", Value(std::int64_t{1})}, {"route_count", Value(std::int64_t{2})},
            {"ships_before", Value(std::int64_t{4})}, {"escorts_before", Value(std::int64_t{2})},
            {"ships_lost", Value(std::int64_t{1})}, {"escorts_lost", Value(std::int64_t{1})},
            {"raider", Reference(raider, "dillen.force.node")}, {"sea", Reference(sea, "dillen.map.region")}};
        write("dillen.country.convoys", "settlement", Value(settlement));
        reject(settle, "unbound real loss producer");
        write("dillen.country.convoys", "settlement_ready", Value(true));
        reject(settle, "downstream uninitialized ledger rolls back route losses");
        write("dillen.country.strategic", "events_initialized", Value(true));
        const auto beforeLoss = fixture.Save();
        const auto cost = run(settle, "consume explicit committed loss fixture").budget.instructionsConsumed;
        const auto afterLoss = fixture.Save();
        const auto& damaged = std::get<Value::List>(field("dillen.country.convoys", "routes").data);
        Require(Member(damaged[0], "ships") == Value(std::int64_t{3}) && Member(damaged[0], "escorts") == Value(std::int64_t{1})
            && damaged[1] == std::get<Value::List>(routes.data)[1], "actual committed counts not conserved");
        Require(field("dillen.country.production", "convoys") == freeShips && field("dillen.country.production", "escorts") == freeEscorts
            && field("dillen.country.stockpiles", "amounts") == nationalStock
            && fixture.Field(ship, "dillen.force.military", "strength") == Value(1.0), "loss consumer refunded sunk ships or changed unrelated forces/stock");
        const auto& history = std::get<Value::List>(field("dillen.country.strategic", "events").data);
        Require(history.size() == 1 && Member(history.front(), "amount") == Value(-0.25)
            && Member(history.front(), "source_sequence") == Value(std::int64_t{1}), "raid impact is not define divided by actual route count");
        Require(NativeWorldInspector::Member(&field("dillen.country.political_values", "values"), "strat_convoy_impact") == nullptr,
            "loss receipt bypassed incomplete seven-day coverage");
        fixture.Load(afterLoss);
        Require(fixture.Save() == afterLoss && run(settle, "duplicate settlement after reload").effects.commands.empty(), "settlement replay applied losses twice");
        fixture.Load(beforeLoss);
        run(settle, "loss replay");
        Require(fixture.Save() == afterLoss, "loss replay differs in authoritative bytes");
        fixture.Load(beforeLoss);
        Require(cost > 1 && cost <= policy.instructionBudget, "invalid measured settlement cost");
        limited.instructionBudget = static_cast<std::uint32_t>(cost - 1);
        const auto failed = fixture.Execute(settle, country, limited);
        Require(!failed && failed.budget.status == runtime::AlgorithmBudgetStatus::InstructionBudgetExceeded
            && fixture.Save() == beforeLoss, "late settlement budget failure was not atomic");
        settlement["ships_lost"] = Value(std::int64_t{5});
        write("dillen.country.convoys", "settlement", Value(settlement));
        reject(settle, "loss exceeds real allocated ships");
        fixture.Load(beforeLoss);
        settlement["ships_lost"] = Value(std::int64_t{0});
        settlement["escorts_lost"] = Value(std::int64_t{0});
        write("dillen.country.convoys", "settlement", Value(settlement));
        run(settle, "selected encounter with zero actual losses");
        Require(field("dillen.country.convoys", "routes") == routes
            && Member(std::get<Value::List>(field("dillen.country.strategic", "events").data).front(), "amount") == Value(-0.25),
            "raid event was incorrectly made proportional to sunk ships");
        fixture.Load(afterLoss);
        settlement["sequence"] = Value(std::int64_t{2});
        settlement["ships_lost"] = Value(std::int64_t{1});
        write("dillen.country.convoys", "settlement", Value(settlement));
        reject(settle, "stale before-loss allocation snapshot");
        settlement["ships_before"] = Value(std::int64_t{3});
        settlement["escorts_before"] = Value(std::int64_t{1});
        settlement["ships_lost"] = Value(std::int64_t{3});
        settlement["escorts_lost"] = Value(std::int64_t{1});
        write("dillen.country.convoys", "settlement", Value(settlement));
        replay(settle, "all remaining allocated ships lost");
        const auto& exhausted = std::get<Value::List>(field("dillen.country.convoys", "routes").data).front();
        Require(Member(exhausted, "ships") == Value(std::int64_t{0}) && Member(exhausted, "escorts") == Value(std::int64_t{0})
            && field("dillen.country.production", "convoys") == freeShips && field("dillen.country.production", "escorts") == freeEscorts,
            "total losses became negative or returned to the reserve pool");
        Require(fixture.Save(session.Runtime()) == live, "isolated acceptance changed live bytes");
        output << "ROUND9 STRATEGIC ACCEPTANCE PASS isolated consumers: signed seven-day expiry, replay/dedup, escort requirements, committed allocation/loss conservation, rollback. Missing encounter/damage/complete-source producers remain NOT accepted.\n" << std::flush;
    }
    catch (...)
    {
        Require(fixture.Save(session.Runtime()) == live, "live bytes changed during failed isolated acceptance");
        throw;
    }
    Require(fixture.Save(session.Runtime()) == live, "live bytes changed after isolated acceptance");
}

}
