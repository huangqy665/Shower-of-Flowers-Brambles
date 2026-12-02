#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <iostream>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "../native_world_inspector.hpp"
#include "../native_world_session.hpp"
#include "runtime_persistence.hpp"

namespace dillen::apps {

using RoundNineDefectionCompiler = std::function<kernel::AlgorithmSemanticContextTransaction(
    const std::string&, const std::string&, const std::string&)>;

namespace round9_defection_detail {

using Value = kernel::MechanismValue;
using Entity = kernel::EntityId;
using Bytes = std::vector<std::uint8_t>;

inline void Require(bool accepted, const std::string& message)
{
    if (!accepted) throw std::runtime_error("round9 defection cycle: " + message);
}

inline Value Reference(Entity entity, const char* type)
{
    return Value(kernel::MechanismReference{kernel::MechanismReferenceKind::Entity,
        kernel::StableEntityTypeId(type).value, entity.value});
}

inline const Value& Member(const Value& object, const std::string& key)
{
    const auto* found = NativeWorldInspector::Member(&object, key);
    Require(found != nullptr, "missing result member: " + key);
    return *found;
}

inline double Decimal(const Value& value)
{
    return std::get<double>(value.data);
}

inline std::int64_t Integer(const Value& value)
{
    return std::get<std::int64_t>(value.data);
}

inline std::vector<Entity> References(const Value& value)
{
    std::vector<Entity> result;
    for (const auto& item : std::get<Value::List>(value.data))
        result.push_back(Entity{std::get<kernel::MechanismReference>(item.data).value});
    std::sort(result.begin(), result.end());
    Require(std::adjacent_find(result.begin(), result.end()) == result.end(), "duplicate collected identity");
    return result;
}

inline std::vector<Entity> Sorted(std::vector<Entity> entities)
{
    std::sort(entities.begin(), entities.end());
    return entities;
}

class Fixture
{
public:
    explicit Fixture(host::StandaloneSession& session)
        : session(session), world(session.World()), runtime(world, session.Catalog())
    {
        Load(Save(session.Runtime()));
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

    const Value& Field(Entity entity, const std::string& component, const std::string& name) const
    {
        const auto type = kernel::StableComponentTypeId(component);
        const auto slot = session.Catalog().ResolveComponentFieldSlot(type, 1, name);
        const auto* record = world.Components().Find(entity, type);
        Require(record && slot, "missing field " + component + "." + name);
        return record->values.at(slot->value);
    }

    void Set(kernel::WorldTransaction& change, Entity entity, const std::string& component,
        const std::string& name, Value value) const
    {
        const auto type = kernel::StableComponentTypeId(component);
        const auto slot = session.Catalog().ResolveComponentFieldSlot(type, 1, name);
        Require(slot.has_value(), "missing schema " + component + "." + name);
        change.commands.push_back(kernel::WorldCommand::SetComponentField(entity, type, *slot, std::move(value)));
    }

    std::vector<Entity> Related(Entity entity, const std::string& name, bool incoming = false) const
    {
        const auto type = kernel::StableRelationTypeId(name);
        const auto& edges = incoming ? world.Relations().Incoming(type, entity) : world.Relations().Outgoing(type, entity);
        std::vector<Entity> result;
        for (const auto identity : edges)
        {
            const auto* edge = world.Relations().Find(identity);
            Require(edge != nullptr, "missing indexed relation");
            result.push_back(incoming ? edge->source : edge->target);
        }
        return Sorted(std::move(result));
    }

    void Add(kernel::WorldTransaction& change, const char* relation, Entity source, Entity target) const
    {
        change.commands.push_back(kernel::WorldCommand::AddRelation(kernel::StableRelationTypeId(relation), source, target));
    }

    void Replace(kernel::WorldTransaction& change, Entity entity, const char* relation, Entity target) const
    {
        const auto type = kernel::StableRelationTypeId(relation);
        for (const auto old : Related(entity, relation))
            change.commands.push_back(kernel::WorldCommand::RemoveRelation(kernel::StableRelationId(type, entity, old)));
        Add(change, relation, entity, target);
    }

    void Apply(const kernel::WorldTransaction& change)
    {
        Require(static_cast<bool>(runtime.ApplyImmediate(change, world.Tick())), "isolated fixture setup rejected");
    }

    runtime::SemanticTransactionResult Execute(const kernel::AlgorithmSemanticContextTransaction& program,
        const kernel::AlgorithmExecutionPolicy& policy)
    {
        const auto clock = NativeWorldClockBinding().entity;
        const auto type = kernel::StableEntityTypeId("dillen.world.state");
        runtime::SemanticEffectArguments arguments;
        arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            type.value, clock.value, {}};
        for (const auto& role : program.effects.subject.roles)
        {
            if (role.schema.name == "world") arguments.roles.push_back(std::vector<kernel::MechanismReference>{
                {kernel::MechanismReferenceKind::Entity, type.value, clock.value}});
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

inline void CheckRoundNineDefectionCycle(host::StandaloneSession& session,
    const RoundNineDefectionCompiler& compile, const kernel::AlgorithmExecutionPolicy& normalPolicy,
    std::ostream& output = std::cout)
{
    using namespace round9_defection_detail;
    Require(session.IsReady(), "requires an existing ready GUI session");
    Fixture fixture(session);
    const auto liveBefore = fixture.Save(session.Runtime());
    try
    {
        NativeWorldInspector inspector(session);
        const auto clock = NativeWorldClockBinding();
        const auto world = clock.entity;
        const auto actor = inspector.Country("CHI"), enemy = inspector.Country("CHC");
        Require(actor && enemy, "requires real CHI/CHC identities");
        std::map<Entity, Entity> capitals;
        for (const auto country : {actor, enemy})
        {
            const auto found = fixture.Related(country, "dillen.country.capital_region");
            Require(found.size() == 1 && fixture.Related(found.front(), "dillen.country.controls_region", true)
                == std::vector<Entity>{country}, "fixture country needs its own controlled capital");
            Require(fixture.Field(country, "dillen.country.officers", "initialized") == Value(true),
                "fixture country has no initialized officer pool");
            capitals.emplace(country, found.front());
        }
        bool hostile = false;
        for (const auto war : inspector.Entities("dillen.war"))
        {
            const auto attackers = fixture.Related(war, "dillen.war.attacker");
            const auto defenders = fixture.Related(war, "dillen.war.defender");
            const auto contains = [](const auto& values, Entity entity) {
                return std::find(values.begin(), values.end(), entity) != values.end();
            };
            hostile = hostile || (contains(attackers, actor) && contains(defenders, enemy))
                || (contains(attackers, enemy) && contains(defenders, actor));
        }
        Require(hostile, "requires a real CHI/CHC war; no fabricated hostility");
        host::WorldClockReading reading;
        std::string message;
        Require(host::ReadWorldClock(session.Runtime(), clock, reading, message), message);
        const auto* calendarDefinition = session.StaticDefinitions().Find(reading.calendar);
        Require(calendarDefinition != nullptr, "calendar definition missing");
        kernel::FixedCalendar calendar;
        calendar.unitsPerDay = static_cast<std::uint64_t>(Integer(calendarDefinition->fields.at(clock.unitsPerDayField)));
        calendar.unitsPerTick = static_cast<std::uint64_t>(Integer(calendarDefinition->fields.at(clock.unitsPerTickField)));
        for (const auto& length : std::get<Value::List>(calendarDefinition->fields.at(clock.monthLengthsField).data))
            calendar.monthLengths.push_back(static_cast<std::uint64_t>(Integer(length)));
        std::uint64_t units = 0;
        Require(calendar.unitsPerDay > 0 && calendar.Encode(reading.date, units, message), "invalid calendar: " + message);
        const auto day = static_cast<std::int64_t>(units / calendar.unitsPerDay);
        const auto chooseLand = [&](Entity country, std::size_t count) {
            std::vector<Entity> chosen;
            for (const auto province : fixture.Related(country, "dillen.country.controls_region"))
            {
                if (fixture.Field(province, "dillen.map.geography", "is_sea") != Value(std::int64_t{0})
                    || !fixture.Related(province, "dillen.country.capital_region", true).empty()) continue;
                const auto stationed = fixture.Related(province, "dillen.force.location", true);
                if (!std::all_of(stationed.begin(), stationed.end(), [&](Entity unit) {
                    const auto owners = fixture.Related(unit, "dillen.country.force_node", true);
                    return owners == std::vector<Entity>{actor} || owners == std::vector<Entity>{enemy};
                })) continue;
                chosen.push_back(province);
                if (chosen.size() == count) break;
            }
            Require(chosen.size() == count, "not enough real non-capital fixture land provinces");
            return chosen;
        };
        const auto pocket = chooseLand(actor, 3), exterior = chooseLand(enemy, 2);
        std::vector<Entity> sea;
        for (const auto province : inspector.Entities("dillen.map.region"))
            if (fixture.Field(province, "dillen.map.geography", "is_sea") == Value(std::int64_t{1})
                && fixture.Related(province, "dillen.force.location", true).empty())
            {
                sea.push_back(province);
                if (sea.size() == 2) break;
            }
        Require(sea.size() == 2, "requires two real empty sea provinces");
        std::map<std::string, Value> models;
        for (const auto unit : inspector.Entities("dillen.force.node"))
        {
            const auto kind = NativeWorldInspector::Text(inspector.Field(unit, "dillen.force.node", "kind"));
            if (kind != "regiment" && kind != "ship") continue;
            const auto* model = NativeWorldInspector::Member(inspector.Field(unit, "dillen.force.node", "values"), "type");
            if (!model || !std::holds_alternative<kernel::MechanismReference>(model->data)) continue;
            const auto* resolved = session.StaticDefinitions().Resolve(std::get<kernel::MechanismReference>(model->data));
            if (!resolved) continue;
            const auto officers = resolved->fields.find("officers");
            if (kind == "regiment" && (officers == resolved->fields.end()
                || !std::holds_alternative<double>(officers->second.data) || Decimal(officers->second) <= 0.0)) continue;
            models.emplace(kind, *model);
        }
        for (const auto& definition : session.StaticDefinitions().All())
        {
            if (definition.type != kernel::StableStaticDefinitionTypeId("dillen.unit.definition")) continue;
            const auto found = definition.fields.find("type");
            if (found == definition.fields.end()) continue;
            const auto kind = found->second == Value("land") ? "regiment" : found->second == Value("naval") ? "ship" : "";
            const auto officers = definition.fields.find("officers");
            if (std::string(kind) == "regiment" && (officers == definition.fields.end()
                || !std::holds_alternative<double>(officers->second.data) || Decimal(officers->second) <= 0.0)) continue;
            if (*kind) models.emplace(kind, Value(kernel::MakeStaticDefinitionReference(definition.type, definition.id)));
        }
        Require(models.count("regiment") && models.count("ship"), "real regiment/ship model definitions missing");
        const auto* model = session.StaticDefinitions().Resolve(std::get<kernel::MechanismReference>(models.at("regiment").data));
        Require(model && model->fields.count("officers"), "fixture regiment has no officer requirement");
        const auto defectingRequired = Decimal(model->fields.at("officers")) * 3.0;
        Require(defectingRequired > 0.0, "fixture requires a positive real officer requirement");
        kernel::WorldTransaction setup;
        std::set<Entity> cut(pocket.begin(), pocket.end());
        cut.insert(exterior.begin(), exterior.end());
        cut.insert(sea.begin(), sea.end());
        for (const auto& capital : capitals) cut.insert(capital.second);
        const std::set<kernel::RelationTypeId> mapRelations{kernel::StableRelationTypeId("dillen.map.borders"),
            kernel::StableRelationTypeId("dillen.map.land_connection"), kernel::StableRelationTypeId("dillen.map.port_sea")};
        for (const auto& entry : fixture.world.Relations().All())
            if (mapRelations.count(entry.second.type) && (cut.count(entry.second.source) || cut.count(entry.second.target)))
                setup.commands.push_back(kernel::WorldCommand::RemoveRelation(entry.first));
        for (const auto country : {actor, enemy})
            for (const auto unit : fixture.Related(country, "dillen.country.force_node"))
                fixture.Replace(setup, unit, "dillen.force.location", capitals.at(country));
        fixture.Add(setup, "dillen.map.borders", pocket[0], pocket[1]);
        fixture.Add(setup, "dillen.map.land_connection", pocket[1], pocket[2]);
        for (const auto province : exterior) fixture.Add(setup, "dillen.map.borders", province, capitals.at(enemy));
        for (const auto province : pocket)
        {
            fixture.Set(setup, province, "dillen.supply.province", "inventory_initialized", Value(true));
            fixture.Set(setup, province, "dillen.supply.province", "capital_alias", Value(false));
            fixture.Set(setup, province, "dillen.supply.province", "amounts",
                Value(Value::Object{{"supplies", Value(15.0)}, {"fuel", Value(7.0)}}));
            fixture.Set(setup, province, "dillen.defection.visit", "day", Value(day - 1));
            fixture.Set(setup, province, "dillen.defection.visit", "checked_actors", Value(Value::List{}));
        }
        const auto forceType = kernel::StableEntityTypeId("dillen.force.node");
        const auto definition = kernel::StableEntityDefinitionId(forceType, "dillen.force.runtime_node");
        Require(session.Catalog().FindEntityDefinition(definition) != nullptr, "mounted runtime node template missing");
        std::uint64_t ordinal = 9000000;
        const auto create = [&](const std::string& kind, Entity country, Entity province, Entity parent = {}) {
            while (fixture.world.Entities().Find(kernel::StableEntityId(definition, ordinal))) ++ordinal;
            const auto entity = kernel::StableEntityId(definition, ordinal++);
            setup.commands.push_back(kernel::WorldCommand::InstantiateEntity(definition, ordinal - 1));
            fixture.Set(setup, entity, "dillen.force.node", "key", Value("round9_cycle_fixture_" + std::to_string(entity.value)));
            fixture.Set(setup, entity, "dillen.force.node", "kind", Value(kind));
            fixture.Set(setup, entity, "dillen.force.node", "values",
                Value(models.count(kind) ? Value::Object{{"type", models.at(kind)}} : Value::Object{}));
            fixture.Set(setup, entity, "dillen.force.military", "initialized", Value(true));
            fixture.Set(setup, entity, "dillen.force.military", "strength", Value(10.0));
            fixture.Set(setup, entity, "dillen.force.military", "organisation", Value(5.0));
            fixture.Add(setup, "dillen.country.force_node", country, entity);
            fixture.Add(setup, "dillen.force.location", entity, province);
            if (parent) fixture.Add(setup, "dillen.force.parent", entity, parent);
            return entity;
        };
        const auto firstDivision = create("division", actor, pocket[0]);
        const auto secondDivision = create("division", actor, pocket[1]);
        const std::vector<Entity> leaves{create("regiment", actor, pocket[0], firstDivision),
            create("regiment", actor, pocket[0], firstDivision), create("regiment", actor, pocket[1], secondDivision)};
        std::vector<Entity> members{firstDivision, secondDivision};
        members.insert(members.end(), leaves.begin(), leaves.end());
        const std::array<double, 3> demand{2.0, 3.0, 1.0};
        for (std::size_t index = 0; index < leaves.size(); ++index)
        {
            const auto leaf = leaves[index];
            fixture.Set(setup, leaf, "dillen.force.military", "paid_effective_ready", Value(true));
            fixture.Set(setup, leaf, "dillen.force.military", "paid_effective_attributes",
                Value(Value::Object{{"max_strength", Value(20.0)}, {"max_organisation", Value(10.0)}}));
            fixture.Set(setup, leaf, "dillen.supply.unit", "demand_known", Value(true));
            fixture.Set(setup, leaf, "dillen.supply.unit", "demand_day", Value(day));
            fixture.Set(setup, leaf, "dillen.supply.unit", "demand", Value(Value::Object{{"supplies", Value(demand[index])}}));
            fixture.Set(setup, leaf, "dillen.supply.unit", "direct_land_status", Value("unreachable"));
            fixture.Set(setup, leaf, "dillen.supply.unit", "direct_land_day", Value(day));
            fixture.Set(setup, leaf, "dillen.supply.unit", "direct_land_country", Reference(actor, "dillen.country"));
            fixture.Set(setup, leaf, "dillen.supply.unit", "direct_land_origin", Reference(pocket[index == 2 ? 1 : 0], "dillen.map.region"));
            fixture.Set(setup, leaf, "dillen.supply.unit", "carried",
                Value(Value::Object{{"supplies", Value(999.0)}, {"source", Value("explicit_cycle_arrival_receipt")}}));
        }
        std::vector<Entity> guards, fleets, ships;
        for (std::size_t index = 0; index < exterior.size(); ++index)
        {
            guards.push_back(create("regiment", enemy, exterior[index], create("division", enemy, exterior[index])));
            fleets.push_back(create("navy", enemy, sea[index]));
            ships.push_back(create("ship", enemy, sea[index], fleets.back()));
        }
        ships.push_back(create("ship", enemy, sea[0], fleets[0]));
        const auto leaders = fixture.Related(actor, "dillen.commander.country", true);
        Require(!leaders.empty(), "real commander identity missing");
        const auto leader = leaders.front();
        for (const auto previous : fixture.Related(leader, "dillen.force.commander", true))
            setup.commands.push_back(kernel::WorldCommand::RemoveRelation(kernel::StableRelationId(
                kernel::StableRelationTypeId("dillen.force.commander"), previous, leader)));
        fixture.Add(setup, "dillen.force.commander", firstDivision, leader);
        fixture.Set(setup, actor, "dillen.country.officers", "required",
            Value(Decimal(fixture.Field(actor, "dillen.country.officers", "required")) + defectingRequired));
        fixture.Set(setup, world, "dillen.defection.state", "last_day", Value(day - 1));
        fixture.Set(setup, world, "dillen.defection.state", "work", Value(Value::Object{}));
        fixture.Apply(setup);
        const auto base = fixture.Save();
        const auto compileWorld = [&](const std::string& effect) { return compile(effect, "dillen.world.state", "game.defection"); };
        const auto collect = compileWorld("collect_pocket = yes"), boundary = compileWorld("inspect_boundary = yes");
        const auto gather = compileWorld("gather_pocket_inputs = yes"), score = compileWorld("score_pocket = yes");
        const auto daily = compileWorld("daily_check = yes");
        const auto failingTail = compileWorld("daily_check = yes score_pocket = yes");
        auto dailyPolicy = normalPolicy;
        dailyPolicy.instructionBudget = 64000000;
        output << "ROUND9 DEFECTION CYCLE BEGIN explicit isolated graph/templates, NOT historical start or supply/production acceptance"
            << " normal_budget=" << normalPolicy.instructionBudget << " daily_existing_budget=" << dailyPolicy.instructionBudget
            << " warning_us=" << normalPolicy.wallClockWarningMicroseconds << " failure_policy=" << static_cast<int>(normalPolicy.failurePolicy)
            << " script_slice=" << normalPolicy.scriptSliceInstructionBudget << " script_memory=" << normalPolicy.scriptMemoryLimitBytes
            << " day=" << day << '\n' << std::flush;
        const auto work = [&]() -> const Value& { return fixture.Field(world, "dillen.defection.state", "work"); };
        const auto execute = [&](const auto& program, const auto& policy, const std::string& label) {
            const auto result = fixture.Execute(program, policy);
            output << "ROUND9 DEFECTION COST " << label << " limit=" << policy.instructionBudget
                << " instructions=" << result.budget.instructionsConsumed << " elapsed_us=" << result.budget.elapsedMicroseconds
                << " committed=" << static_cast<bool>(result) << '\n' << std::flush;
            Require(static_cast<bool>(result), label + ": " + result.precondition.message + result.effects.message);
            return result;
        };
        struct Case { const char* name; bool island; bool empty; bool incomplete; bool zero; bool missing; };
        const std::array<Case, 7> cases{{{"land", false, false, false, false, false},
            {"empty-exterior", false, true, false, false, false}, {"unguarded-land", false, false, true, false, false},
            {"island", true, false, false, false, false}, {"partial-island", true, false, true, false, false},
            {"zero-probability", false, false, false, true, false}, {"missing-demand", false, false, false, false, true}}};
        std::size_t observedTransfers = 0, observedMisses = 0;
        for (const auto& scenario : cases)
        {
            fixture.Load(base);
            kernel::WorldTransaction change;
            if (!scenario.empty)
            {
                const auto& edges = scenario.island ? sea : exterior;
                for (const auto province : {pocket[0], pocket[2]})
                    for (const auto edge : edges) fixture.Add(change, "dillen.map.borders", province, edge);
                if (scenario.island) fixture.Add(change, "dillen.map.port_sea", pocket[0], sea[0]);
            }
            if (scenario.incomplete)
            {
                if (scenario.island)
                {
                    fixture.Replace(change, ships[1], "dillen.force.location", sea[0]);
                    fixture.Replace(change, fleets[1], "dillen.force.location", sea[0]);
                }
                else fixture.Replace(change, guards[1], "dillen.force.location", capitals.at(enemy));
            }
            if (scenario.zero)
            {
                for (const auto province : pocket) fixture.Set(change, province, "dillen.supply.province", "amounts",
                    Value(Value::Object{{"supplies", Value(30.0)}, {"fuel", Value(7.0)}}));
                for (const auto leaf : leaves)
                {
                    fixture.Set(change, leaf, "dillen.force.military", "strength", Value(20.0));
                    fixture.Set(change, leaf, "dillen.force.military", "organisation", Value(10.0));
                }
            }
            if (scenario.missing) fixture.Set(change, leaves[0], "dillen.supply.unit", "demand_known", Value(false));
            if (!change.commands.empty()) fixture.Apply(change);
            const auto before = fixture.Save();
            kernel::WorldTransaction seed;
            fixture.Set(seed, world, "dillen.defection.state", "last_day", Value(day));
            fixture.Set(seed, world, "dillen.defection.state", "work", Value(Value::Object{
                {"actor", Reference(actor, "dillen.country")}, {"origin", Reference(pocket[0], "dillen.map.region")},
                {"inputs_ready", Value(true)}, {"status", Value("not_enclosed")}}));
            fixture.Apply(seed);
            execute(collect, normalPolicy, std::string(scenario.name) + "/collect");
            Require(References(Member(work(), "provinces")) == Sorted(pocket)
                && References(Member(work(), "members")) == Sorted(members), "automatic collect lost empty land or counted extra units");
            Require(References(Member(work(), "land_boundary")) == (scenario.empty || scenario.island ? std::vector<Entity>{} : Sorted(exterior))
                && References(Member(work(), "sea_boundary")) == (scenario.island ? Sorted(sea) : std::vector<Entity>{}),
                "internal/duplicate map edges leaked into automatic exterior");
            execute(boundary, normalPolicy, std::string(scenario.name) + "/boundary");
            const bool enclosed = !scenario.empty && !scenario.incomplete;
            Require(Member(work(), "enclosed") == Value(enclosed), "incorrect complete exterior requirement");
            if (enclosed)
            {
                Require(References(Member(work(), "recipients")) == std::vector<Entity>{enemy}
                    && References(Member(work(), "boundary_members")) == Sorted(scenario.island ? ships : guards),
                    "boundary did not deduplicate actual hostile leaves");
                Require(Member(Member(Member(work(), "contributions"), "CHC"), "weight") == Value(scenario.island ? 3.0 : 20.0),
                    "fleet/ship duplicate or wrong naval contribution metric");
                execute(gather, normalPolicy, std::string(scenario.name) + "/gather");
                Require(Member(work(), "inputs_ready") == Value(!scenario.missing), "gather readiness disagrees with fixture");
                if (!scenario.missing)
                {
                    Require(Member(work(), "capacity") == Value(90.0) && Member(work(), "carried") == Value(scenario.zero ? 90.0 : 45.0)
                        && References(Member(work(), "counted_supply_provinces")) == Sorted(pocket)
                        && Member(work(), "strength_total") == Value(scenario.zero ? 60.0 : 30.0)
                        && Member(work(), "full_strength") == Value(60.0)
                        && Member(work(), "organisation") == Value(scenario.zero ? 30.0 : 15.0)
                        && Member(work(), "max_organisation") == Value(30.0) && Member(work(), "battle_present") == Value(false),
                        "shared pool/demand/leaf totals differ from declared fixture");
                    execute(score, normalPolicy, std::string(scenario.name) + "/score");
                    Require(Integer(Member(work(), "probability_million")) == (scenario.zero ? 0 : 225000), "native weighted score mismatch");
                }
            }
            fixture.Load(before);
            const auto nodes = fixture.world.Entities().FindByType(forceType);
            const auto initialChecks = Integer(fixture.Field(world, "dillen.defection.state", "checks"));
            const auto streams = fixture.world.RngStreams().All();
            std::map<Entity, Value> stock, strength, organisation, receipts;
            std::map<Entity, std::vector<Entity>> owners, parents;
            for (const auto province : pocket)
            {
                stock.emplace(province, fixture.Field(province, "dillen.supply.province", "amounts"));
                owners.emplace(province, fixture.Related(province, "dillen.country.owns_region", true));
            }
            for (const auto member : members)
            {
                strength.emplace(member, fixture.Field(member, "dillen.force.military", "strength"));
                organisation.emplace(member, fixture.Field(member, "dillen.force.military", "organisation"));
                receipts.emplace(member, fixture.Field(member, "dillen.supply.unit", "carried"));
                parents.emplace(member, fixture.Related(member, "dillen.force.parent"));
            }
            const auto actorStocks = fixture.Field(actor, "dillen.country.stockpiles", "amounts");
            const auto enemyStocks = fixture.Field(enemy, "dillen.country.stockpiles", "amounts");
            const auto actorPool = Decimal(fixture.Field(actor, "dillen.country.officers", "pool"));
            const auto enemyPool = Decimal(fixture.Field(enemy, "dillen.country.officers", "pool"));
            const auto actorRequired = Decimal(fixture.Field(actor, "dillen.country.officers", "required"));
            const auto result = execute(daily, dailyPolicy, std::string(scenario.name) + "/daily");
            const auto after = fixture.Save();
            const auto& dailyReceipts = std::get<Value::List>(fixture.Field(world, "dillen.defection.state", "receipts").data);
            const Value* selected = nullptr;
            std::int64_t scored = 0;
            const auto streamId = kernel::StableRngStreamId("dillen.events.effects");
            const auto stream = streams.find(streamId);
            Require(stream != streams.end(), "real event RNG stream missing");
            auto drawCount = stream->second.drawCount;
            for (const auto& receipt : dailyReceipts)
            {
                const auto probability = Integer(Member(receipt, "probability_million"));
                const auto roll = Integer(Member(receipt, "roll"));
                const auto status = Member(receipt, "status");
                if (status == Value("scored") || status == Value("transferred")) ++scored;
                if (roll >= 0)
                {
                    Require(probability > 0 && probability <= 750000 && roll < 1000000, "invalid sampled probability/roll");
                    const auto threshold = (std::uint64_t{0} - 1000000) % 1000000;
                    std::uint64_t draw = 0;
                    do { draw = kernel::DeterministicRngValue(stream->second.seed, drawCount++); } while (draw < threshold);
                    Require(roll == static_cast<std::int64_t>(draw % 1000000), "daily draw differs from preserved RNG sequence");
                    Require((status == Value("transferred")) == (roll < probability), "receipt contradicts draw");
                }
                if (Member(receipt, "actor") != Reference(actor, "dillen.country")) continue;
                const auto origin = Entity{std::get<kernel::MechanismReference>(Member(receipt, "origin").data).value};
                if (std::find(pocket.begin(), pocket.end(), origin) == pocket.end()) continue;
                Require(selected == nullptr, "one circle sampled separately for multiple provinces/formations");
                selected = &receipt;
            }
            Require(selected && Integer(Member(*selected, "provinces")) == 3 && Integer(Member(*selected, "members")) == 5,
                "daily failed to discover the complete fixture circle");
            Require(Integer(fixture.Field(world, "dillen.defection.state", "checks")) - initialChecks == scored,
                "check counter and scored receipts disagree");
            Require(fixture.world.RngStreams().All().size() == streams.size(), "daily created/deleted an RNG stream");
            for (const auto& original : streams)
            {
                const auto* current = fixture.world.RngStreams().Find(original.first);
                Require(current && current->seed == original.second.seed
                    && current->drawCount == (original.first == streamId ? drawCount : original.second.drawCount),
                    "extra RNG draw, reseed or unrelated stream mutation");
            }
            const auto roll = Integer(Member(*selected, "roll"));
            const auto probability = Integer(Member(*selected, "probability_million"));
            const bool transferred = enclosed && !scenario.missing && roll >= 0 && roll < probability;
            Require(probability == (enclosed && !scenario.missing && !scenario.zero ? 225000 : 0), "daily score differs from collected inputs");
            Require((enclosed && !scenario.missing && !scenario.zero) ? roll >= 0 : roll == -1, "unexpected/missing circle draw");
            Require(Member(*selected, "status") == Value(transferred ? "transferred" : !enclosed ? "not_enclosed"
                : scenario.missing ? "missing_supply_demand_or_effective_inputs" : "scored"), "wrong daily rejection/outcome diagnostic");
            const auto expectedOwner = transferred ? enemy : actor;
            for (const auto province : pocket)
            {
                Require(fixture.Related(province, "dillen.country.controls_region", true) == std::vector<Entity>{expectedOwner}
                    && fixture.Related(province, "dillen.country.owns_region", true) == owners.at(province)
                    && fixture.Field(province, "dillen.supply.province", "amounts") == stock.at(province), "province/control/shared pool mismatch");
                const auto checked = References(fixture.Field(province, "dillen.defection.visit", "checked_actors"));
                Require(fixture.Field(province, "dillen.defection.visit", "day") == Value(day)
                    && std::find(checked.begin(), checked.end(), actor) != checked.end(), "missing same-day actor mark");
            }
            for (const auto member : members)
                Require(fixture.Related(member, "dillen.country.force_node", true) == std::vector<Entity>{expectedOwner}
                    && fixture.Related(member, "dillen.force.parent") == parents.at(member)
                    && fixture.Field(member, "dillen.force.military", "strength") == strength.at(member)
                    && fixture.Field(member, "dillen.force.military", "organisation") == organisation.at(member)
                    && fixture.Field(member, "dillen.supply.unit", "carried") == receipts.at(member), "unit identity/hierarchy/receipt mismatch");
            Require(fixture.Related(leader, "dillen.commander.country") == std::vector<Entity>{expectedOwner}
                && fixture.Related(leader, "dillen.force.commander", true) == std::vector<Entity>{firstDivision}, "commander identity/posting mismatch");
            const double moved = transferred ? actorPool * defectingRequired / actorRequired : 0.0;
            Require(std::abs(Decimal(fixture.Field(actor, "dillen.country.officers", "pool")) - actorPool + moved) < 0.011
                && std::abs(Decimal(fixture.Field(enemy, "dillen.country.officers", "pool")) - enemyPool - moved) < 0.011
                && fixture.Field(actor, "dillen.country.stockpiles", "amounts") == actorStocks
                && fixture.Field(enemy, "dillen.country.stockpiles", "amounts") == enemyStocks, "officer conservation/national inventory mismatch");
            for (const auto node : nodes) Require(fixture.world.Entities().Find(node) != nullptr, "daily deleted a force identity");
            for (const auto node : fixture.world.Entities().FindByType(forceType))
                if (std::find(nodes.begin(), nodes.end(), node) == nodes.end())
                    Require(fixture.Field(node, "dillen.force.node", "kind") != Value("regiment")
                        && fixture.Field(node, "dillen.force.node", "kind") != Value("ship"), "daily cloned a minimum unit");
            fixture.Load(after);
            Require(fixture.Save() == after, "post-cycle save/reload changed authoritative bytes");
            const auto revision = fixture.world.Revision();
            const auto duplicate = execute(daily, normalPolicy, std::string(scenario.name) + "/same-day-after-reload");
            Require(duplicate.effects.commands.empty() && fixture.world.Revision() == revision,
                "same-day replay emitted mutations or another draw");
            const auto duplicateAfter = fixture.Save();
            fixture.Load(after);
            execute(daily, normalPolicy, std::string(scenario.name) + "/same-day-replay");
            Require(fixture.Save() == duplicateAfter, "same-day persistence replay diverged");
            fixture.Load(before);
            execute(daily, dailyPolicy, std::string(scenario.name) + "/cycle-replay");
            Require(fixture.Save() == after, "full daily replay differs in RNG/receipts/world/queues");
            if (std::string(scenario.name) == "land")
            {
                fixture.Load(before);
                auto limited = dailyPolicy;
                Require(result.budget.instructionsConsumed > 1 && result.budget.instructionsConsumed <= dailyPolicy.instructionBudget,
                    "invalid measured daily instruction count");
                limited.instructionBudget = static_cast<std::uint32_t>(result.budget.instructionsConsumed - 1);
                const auto failed = fixture.Execute(daily, limited);
                Require(!failed && failed.budget.status == runtime::AlgorithmBudgetStatus::InstructionBudgetExceeded
                    && fixture.Save() == before, "late budget failure did not roll back all bytes");
                const auto tail = fixture.Execute(failingTail, dailyPolicy);
                Require(!tail && tail.budget.status != runtime::AlgorithmBudgetStatus::InstructionBudgetExceeded
                    && tail.budget.instructionsConsumed >= result.budget.instructionsConsumed && fixture.Save() == before,
                    "post-daily required-effect failure did not roll back RNG/visits/transfers");
                output << "ROUND9 DEFECTION ROLLBACK late_budget=" << limited.instructionBudget
                    << " consumed=" << failed.budget.instructionsConsumed << " tail_consumed=" << tail.budget.instructionsConsumed
                    << " tail_message=" << tail.effects.message << '\n' << std::flush;
            }
            if (transferred) ++observedTransfers;
            else if (roll >= 0) ++observedMisses;
            Require(fixture.Save(session.Runtime()) == liveBefore, "fixture mutated live-session bytes");
            output << "ROUND9 DEFECTION CYCLE CASE PASS " << scenario.name << " probability_million=" << probability
                << " roll=" << roll << " transferred=" << transferred << '\n' << std::flush;
        }
        output << "ROUND9 DEFECTION CYCLE PASS cases=7 observed_transfers=" << observedTransfers
            << " observed_positive_probability_misses=" << observedMisses
            << " RNG unmodified; unobserved random branches remain uncovered; not historical opening, supply producers or scheduler-tick acceptance\n"
            << std::flush;
    }
    catch (...)
    {
        Require(fixture.Save(session.Runtime()) == liveBefore, "live bytes changed during failed isolated acceptance");
        throw;
    }
    Require(fixture.Save(session.Runtime()) == liveBefore, "live bytes changed after isolated acceptance");
}

}
