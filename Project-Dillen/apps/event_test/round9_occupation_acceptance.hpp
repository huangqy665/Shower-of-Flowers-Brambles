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
#include "fixed_point.hpp"
#include "runtime_persistence.hpp"

namespace dillen::apps {

namespace round9_occupation_detail {

using Value = kernel::MechanismValue;
using Entity = kernel::EntityId;
using Bytes = std::vector<std::uint8_t>;
using Compiler = std::function<kernel::AlgorithmSemanticContextTransaction(
    const std::string&, const std::string&, const std::string&)>;

inline void Require(bool accepted, const std::string& message)
{
    if (!accepted) throw std::runtime_error("round9 occupation: " + message);
}

inline const Value& Member(const Value& object, const std::string& key)
{
    const auto* result = NativeWorldInspector::Member(&object, key);
    Require(result != nullptr, "missing member " + key);
    return *result;
}

inline double Number(const Value& value)
{
    if (const auto* decimal = std::get_if<double>(&value.data)) return *decimal;
    if (const auto* integer = std::get_if<std::int64_t>(&value.data)) return static_cast<double>(*integer);
    throw std::runtime_error("round9 occupation: expected numeric value");
}

inline std::int64_t Integer(const Value& value) { return std::get<std::int64_t>(value.data); }

inline Value Reference(Entity entity, const char* type)
{
    return Value(kernel::MechanismReference{kernel::MechanismReferenceKind::Entity,
        kernel::StableEntityTypeId(type).value, entity.value});
}

inline Entity Referenced(const Value& value)
{
    const auto& reference = std::get<kernel::MechanismReference>(value.data);
    Require(reference.kind == kernel::MechanismReferenceKind::Entity, "expected entity reference");
    return Entity{reference.value};
}

inline double Stored(double value)
{
    const auto internal = kernel::DecimalToInternal(value);
    double result = 0;
    Require(internal && kernel::InternalToStorage(internal.scaled, result), "decimal oracle overflow");
    return result;
}

inline void Equal(double actual, double expected, const std::string& name)
{
    Require(std::abs(actual - expected) < 1e-9,
        name + ": actual=" + std::to_string(actual) + " expected=" + std::to_string(expected));
}

inline const kernel::StaticDefinition& Definition(host::StandaloneSession& session,
    const char* type, const std::string& key)
{
    for (const auto& definition : session.StaticDefinitions().All())
    {
        if (definition.type != kernel::StableStaticDefinitionTypeId(type)) continue;
        const auto found = definition.fields.find("source_key");
        if (definition.canonicalName == key || (found != definition.fields.end() && found->second == Value(key)))
            return definition;
    }
    throw std::runtime_error("round9 occupation: missing real Definition " + key);
}

inline std::uint64_t Sample(const kernel::DeterministicRngStream& stream,
    std::uint64_t upper, std::uint64_t& cursor)
{
    Require(upper != 0, "oracle cannot sample an empty set");
    const auto threshold = (std::uint64_t{0} - upper) % upper;
    std::uint64_t draw = 0;
    do { draw = kernel::DeterministicRngValue(stream.seed, cursor++); } while (draw < threshold);
    return draw % upper;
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

    const Value& Field(Entity entity, const char* component, const char* name) const
    {
        const auto type = kernel::StableComponentTypeId(component);
        const auto slot = session.Catalog().ResolveComponentFieldSlot(type, 1, name);
        const auto* record = world.Components().Find(entity, type);
        Require(record && slot && slot->value < record->values.size(), std::string("missing field ") + component + "." + name);
        return record->values.at(slot->value);
    }

    void Set(kernel::WorldTransaction& transaction, Entity entity, const char* component,
        const char* name, Value value) const
    {
        const auto type = kernel::StableComponentTypeId(component);
        const auto slot = session.Catalog().ResolveComponentFieldSlot(type, 1, name);
        Require(slot.has_value(), std::string("missing field layout ") + component + "." + name);
        transaction.commands.push_back(kernel::WorldCommand::SetComponentField(entity, type, *slot, std::move(value)));
    }

    void Apply(const kernel::WorldTransaction& transaction)
    {
        Require(static_cast<bool>(runtime.ApplyImmediate(transaction, world.Tick())), "explicit fixture transaction rejected");
    }

    std::vector<Entity> Related(Entity entity, const char* relation, bool incoming = false) const
    {
        const auto type = kernel::StableRelationTypeId(relation);
        const auto& edges = incoming ? world.Relations().Incoming(type, entity) : world.Relations().Outgoing(type, entity);
        std::vector<Entity> result;
        for (const auto identity : edges)
        {
            const auto* edge = world.Relations().Find(identity);
            Require(edge != nullptr, "dangling indexed relation");
            result.push_back(incoming ? edge->source : edge->target);
        }
        std::sort(result.begin(), result.end());
        return result;
    }

    void Clear(kernel::WorldTransaction& transaction, Entity entity, const char* relation, bool incoming = false) const
    {
        const auto type = kernel::StableRelationTypeId(relation);
        for (const auto other : Related(entity, relation, incoming))
            transaction.commands.push_back(kernel::WorldCommand::RemoveRelation(
                kernel::StableRelationId(type, incoming ? other : entity, incoming ? entity : other)));
    }

    void Link(kernel::WorldTransaction& transaction, const char* relation, Entity source, Entity target) const
    {
        transaction.commands.push_back(kernel::WorldCommand::AddRelation(kernel::StableRelationTypeId(relation), source, target));
    }

    runtime::SemanticTransactionResult Execute(const kernel::AlgorithmSemanticContextTransaction& program,
        Entity subject, const kernel::AlgorithmExecutionPolicy& policy)
    {
        const auto* entity = world.Entities().Find(subject);
        Require(entity != nullptr, "effect subject is absent");
        runtime::SemanticEffectArguments arguments;
        arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            entity->type.value, subject.value, {}};
        for (const auto& role : program.effects.subject.roles)
        {
            Require(role.schema.name == "world", "unexpected required role " + role.schema.name);
            arguments.roles.push_back(std::vector<kernel::MechanismReference>{
                std::get<kernel::MechanismReference>(Reference(NativeWorldClockBinding().entity, "dillen.world.state").data)});
        }
        return runtime.ApplySemanticTransaction(program, arguments, world.Tick(), policy);
    }

    host::StandaloneSession& session;
    world::AuthoritativeWorld world;
    runtime::KernelRuntime runtime;
    persistence::RuntimePersistenceService persistence;
};

inline void CheckStreams(const Fixture& fixture, const kernel::DeterministicRngRegistry::StreamMap& before,
    std::uint64_t expectedCursor)
{
    const auto streamId = kernel::StableRngStreamId("dillen.events.effects");
    Require(fixture.world.RngStreams().All().size() == before.size(), "RNG stream membership changed");
    for (const auto& entry : before)
    {
        const auto* after = fixture.world.RngStreams().Find(entry.first);
        Require(after && after->seed == entry.second.seed
            && after->drawCount == (entry.first == streamId ? expectedCursor : entry.second.drawCount),
            "unexpected RNG draw, reseed or unrelated stream change");
    }
}

}

inline void CheckRoundNineOccupationAcceptance(host::StandaloneSession& session,
    const std::function<kernel::AlgorithmSemanticContextTransaction(
        const std::string&, const std::string&, const std::string&)>& compile,
    const kernel::AlgorithmExecutionPolicy& normalPolicy, std::ostream& output = std::cout)
{
    using namespace round9_occupation_detail;
    Require(session.IsReady(), "requires a ready native-world session");
    Fixture fixture(session);
    const auto liveBefore = fixture.Save(session.Runtime());
    try
    {
        NativeWorldInspector inspector(session);
        const auto algorithm = kernel::StableAlgorithmId("dillen.map.underground_lifecycle");
        const auto* descriptor = session.Catalog().FindAlgorithm(algorithm, 1);
        Require(descriptor && descriptor->executionPolicy.instructionBudget == 1048576,
            "original underground algorithm/budget is unavailable");
        kernel::MechanismInstanceId mountedLifecycle;
        bool needsCreate = false;
        for (const auto& entry : fixture.runtime.Snapshot().All())
        {
            const auto& instance = entry.second;
            if (instance.algorithm != algorithm) continue;
            Require(!mountedLifecycle && instance.algorithmVersion == 1, "underground lifecycle mount is duplicated or has the wrong version");
            mountedLifecycle = instance.id;
            needsCreate = instance.lifecycle == kernel::MechanismLifecycleState::Created && !instance.algorithmInitialized;
            Require(!instance.algorithmFault.isolated, "underground lifecycle already has an isolated runtime fault");
        }
        Require(static_cast<bool>(mountedLifecycle), "real underground lifecycle spawn is missing");
        if (needsCreate)
        {
            std::uint64_t completed = 0;
            std::string message;
            Require(host::AdvanceWorldClock(fixture.runtime, NativeWorldClockBinding(), 1, completed, message)
                && completed == 1, "actual clone startup tick failed: " + message);
            std::size_t createCount = 0;
            for (const auto& invocation : fixture.runtime.LastCreateAlgorithms().invocations)
                if (invocation.target == mountedLifecycle)
                {
                    ++createCount;
                    Require(static_cast<bool>(invocation), "actual underground create failed: " + invocation.message);
                }
            Require(createCount == 1, "startup tick did not execute the existing underground create exactly once");
            output << "ROUND9 UNDERGROUND CREATE existing mount activated by real clone startup tick="
                << fixture.world.Tick() << '\n' << std::flush;
        }
        std::vector<kernel::MechanismCommand> pause;
        kernel::MechanismInstanceId lifecycle;
        for (const auto& entry : fixture.runtime.Snapshot().All())
        {
            const auto& instance = entry.second;
            if (instance.algorithm == algorithm)
            {
                Require(!lifecycle && instance.lifecycle == kernel::MechanismLifecycleState::Active
                    && instance.algorithmInitialized && !instance.algorithmFault.isolated,
                    "underground lifecycle is not active after actual create: state="
                        + std::to_string(static_cast<int>(instance.lifecycle))
                        + " initialized=" + std::to_string(instance.algorithmInitialized)
                        + " fault=" + std::to_string(static_cast<int>(instance.algorithmFault.code)));
                lifecycle = instance.id;
            }
            else if (instance.lifecycle == kernel::MechanismLifecycleState::Active)
                pause.push_back(kernel::MechanismCommand::TransitionLifecycle(instance.id, kernel::MechanismLifecycleState::Paused));
            else Require(instance.lifecycle != kernel::MechanismLifecycleState::Created,
                "uninitialized foreign mechanism prevents isolated scheduler acceptance");
        }
        Require(static_cast<bool>(lifecycle), "real underground lifecycle spawn is missing");
        Require(static_cast<bool>(fixture.runtime.ApplyMechanismImmediate(pause, fixture.world.Tick())), "cannot isolate scheduler clone");

        const auto refreshTechnology = compile("refresh_unit_technology_attributes = yes",
            "dillen.force.node", "game.technology.unit_attributes");
        const auto refreshPaid = compile("refresh_paid_unit_attributes = yes",
            "dillen.force.node", "game.technology.unit_attributes");
        const auto refreshFinal = compile("refresh_paid_unit_effective_attributes = yes",
            "dillen.force.node", "game.technology.unit_attributes");
        const auto suppress = compile("recompute_province_suppression = yes", "dillen.map.region", "game.occupation.runtime");
        const auto grow = compile("process_underground_day = spread", "dillen.map.region", "game.occupation.runtime");
        const auto failAfterDraw = compile("process_underground_day = spread process_underground_day = invalid",
            "dillen.map.region", "game.occupation.runtime");
        const auto invoke = [&](const auto& program, Entity subject, const auto& policy, const std::string& label) {
            const auto result = fixture.Execute(program, subject, policy);
            output << "ROUND9 UNDERGROUND COST " << label << " instructions=" << result.budget.instructionsConsumed
                << " limit=" << policy.instructionBudget << " committed=" << static_cast<bool>(result) << '\n' << std::flush;
            Require(static_cast<bool>(result), label + ": " + result.precondition.message + result.effects.message
                + " source_line=" + std::to_string(result.effects.sourceSpan.begin.line));
            return result;
        };

        Entity formation, controller;
        std::vector<Entity> parts;
        for (const auto candidate : inspector.Entities("dillen.force.node"))
        {
            if (fixture.Field(candidate, "dillen.force.node", "kind") != Value("division")) continue;
            const auto owners = fixture.Related(candidate, "dillen.country.force_node", true);
            const auto children = fixture.Related(candidate, "dillen.force.parent", true);
            if (owners.size() != 1 || children.empty() || !fixture.Related(candidate, "dillen.rebel.force_node", true).empty()
                || fixture.Field(owners.front(), "dillen.country.lifecycle", "active") != Value(true)) continue;
            bool suitable = true, positive = false;
            for (const auto child : children)
            {
                const auto& values = fixture.Field(child, "dillen.force.node", "values");
                const auto* referenceValue = NativeWorldInspector::Member(&values, "type");
                const auto* reference = referenceValue ? std::get_if<kernel::MechanismReference>(&referenceValue->data) : nullptr;
                const auto* definition = reference && reference->kind == kernel::MechanismReferenceKind::StaticDefinition
                    ? session.StaticDefinitions().Find(kernel::StaticDefinitionId{reference->value}) : nullptr;
                const auto& history = fixture.Field(child, "dillen.source.initialization", "history");
                const auto* fields = NativeWorldInspector::Member(&history, "fields");
                const auto* typeSource = fields ? NativeWorldInspector::Member(fields, "type") : nullptr;
                const auto* typeStatus = typeSource ? NativeWorldInspector::Member(typeSource, "status") : nullptr;
                suitable = suitable && fixture.Field(child, "dillen.force.node", "kind") == Value("regiment")
                    && fixture.Field(child, "dillen.force.military", "initialized") == Value(true)
                    && fixture.Related(child, "dillen.country.force_node", true) == owners
                    && fixture.Related(child, "dillen.force.parent") == std::vector<Entity>{candidate}
                    && fixture.Related(child, "dillen.rebel.force_node", true).empty()
                    && typeStatus && *typeStatus == Value("applied") && definition;
                if (definition)
                {
                    const auto suppression = definition->fields.find("suppression");
                    positive = positive || (suppression != definition->fields.end() && Number(suppression->second) > 0);
                }
            }
            if (suitable && positive) { formation = candidate; controller = owners.front(); parts = children; break; }
        }
        Require(static_cast<bool>(formation), "no real OOB formation with applied historical type identities; derived components are not a selection gate");
        std::map<Entity, Value> sourceValues, sourceHistory, sourceAttributes, sourceEffective;
        std::set<Entity> projected;
        const auto preparePaid = [&](Entity part) {
            if (projected.count(part)) return;
            const auto originalValues = fixture.Field(part, "dillen.force.node", "values");
            const auto originalHistory = fixture.Field(part, "dillen.source.initialization", "history");
            const auto originalStrength = fixture.Field(part, "dillen.force.military", "strength");
            const auto originalOrganisation = fixture.Field(part, "dillen.force.military", "organisation");
            invoke(refreshTechnology, part, normalPolicy, "actual-OOB-technology");
            const auto& values = fixture.Field(part, "dillen.force.node", "values");
            const auto* components = NativeWorldInspector::Member(&values, "technology_components");
            Require(components && std::holds_alternative<Value::Object>(components->data),
                "actual OOB technology producer has no installed components: unit=" + std::to_string(part.value)
                + " status=" + NativeWorldInspector::Text(NativeWorldInspector::Member(&values, "technology_component_status")));
            for (const auto* key : {"type", "historical_model", "name", "is_reserve", "is_reserve_origin",
                "experience", "strength", "organisation", "technology_components"})
                if (const auto* original = NativeWorldInspector::Member(&originalValues, key))
                    Require(NativeWorldInspector::Member(&values, key) && Member(values, key) == *original,
                        std::string("technology refresh replaced existing source value ") + key);
            const auto initializedValues = values;
            invoke(refreshPaid, part, normalPolicy, "actual-OOB-paid");
            Require(fixture.Field(part, "dillen.force.military", "paid_attributes_ready") == Value(true),
                "actual installed-component subtotal incomplete: unit=" + std::to_string(part.value));
            Require(fixture.Field(part, "dillen.force.node", "values") == initializedValues
                && fixture.Field(part, "dillen.source.initialization", "history") == originalHistory
                && fixture.Field(part, "dillen.force.military", "strength") == originalStrength
                && fixture.Field(part, "dillen.force.military", "organisation") == originalOrganisation,
                "attribute projection rewrote components, history or current military values");
            projected.insert(part);
        };
        for (const auto part : parts) preparePaid(part);

        std::vector<Entity> ancestry{formation};
        while (ancestry.size() < 4 && fixture.Field(ancestry.back(), "dillen.force.node", "kind") != Value("army"))
        {
            const auto parents = fixture.Related(ancestry.back(), "dillen.force.parent");
            Require(parents.size() <= 1, "historical formation has duplicate parents");
            if (parents.empty()) break;
            const auto kind = fixture.Field(parents.front(), "dillen.force.node", "kind");
            if (kind != Value("army") && !(ancestry.size() == 1 && kind == Value("corps"))) break;
            Require(std::find(ancestry.begin(), ancestry.end(), parents.front()) == ancestry.end(), "cyclic historical command hierarchy");
            ancestry.push_back(parents.front());
        }
        std::set<Entity> retainedHeadquartersLocations;
        if (fixture.Field(ancestry.back(), "dillen.force.node", "kind") == Value("army"))
        {
            const auto commanders = fixture.Related(ancestry.back(), "dillen.force.commander");
            Require(commanders.size() <= 1, "historical army has duplicate commanders");
            if (!commanders.empty()
                && Integer(Member(fixture.Field(commanders.front(), "dillen.commander.state", "values"), "skill")) > 0)
                for (std::size_t index = 1; index < ancestry.size(); ++index)
                {
                    const auto headquarters = ancestry[index];
                    const auto locations = fixture.Related(headquarters, "dillen.force.location");
                    retainedHeadquartersLocations.insert(locations.begin(), locations.end());
                    Entity radioMember;
                    std::pair<std::int64_t, std::int64_t> firstPosition;
                    for (const auto member : fixture.Related(headquarters, "dillen.force.parent", true))
                    {
                        if (fixture.Field(member, "dillen.force.node", "kind") != Value("regiment")) continue;
                        const auto& typeOrigin = Member(Member(fixture.Field(member, "dillen.source.initialization", "history"), "fields"), "type");
                        Require(Member(typeOrigin, "status") == Value("applied"), "HQ radio order requires applied historical type provenance");
                        const auto position = std::make_pair(Integer(Member(typeOrigin, "line")), Integer(Member(typeOrigin, "column")));
                        Require(position.first > 0 && position.second > 0, "HQ radio order has no real source position");
                        Require(!radioMember || position != firstPosition, "HQ radio source order is ambiguous");
                        if (!radioMember || position < firstPosition) { radioMember = member; firstPosition = position; }
                    }
                    if (radioMember) preparePaid(radioMember);
                }
        }
        std::map<std::string, kernel::AlgorithmSemanticContextTransaction> organisationPrograms;
        for (const auto part : parts)
        {
            const auto& reference = std::get<kernel::MechanismReference>(Member(fixture.Field(part, "dillen.force.node", "values"), "type").data);
            const auto* definition = session.StaticDefinitions().Find(kernel::StaticDefinitionId{reference.value});
            Require(definition != nullptr, "actual OOB Definition disappeared");
            const auto& key = std::get<std::string>(definition->fields.at("source_key").data);
            if (organisationPrograms.count(key)) continue;
            std::string quoted = "\"";
            for (const auto character : key)
            {
                Require(character != '\n' && character != '\r', "unit source key cannot contain a line break");
                if (character == '\\' || character == '"') quoted.push_back('\\');
                quoted.push_back(character);
            }
            quoted.push_back('"');
            organisationPrograms.emplace(key, compile("refresh_unit_organisation_input = " + quoted,
                "dillen.country", "game.production.inputs"));
        }

        const auto sponsor = controller == inspector.Country("CHI") ? inspector.Country("JAP") : inspector.Country("CHI");
        Require(sponsor && sponsor != controller && fixture.Field(sponsor, "dillen.country.lifecycle", "active") == Value(true),
            "explicit fixture sponsor is not active");
        const auto& rules = Definition(session, "dillen.underground.rules", "dillen.underground.native");
        const auto& policy = Definition(session, "dillen.occupation_policy.definition", "military_government");
        const auto fixedScale = Integer(rules.fields.at("fixed_scale"));
        const auto faces = static_cast<std::uint64_t>(Integer(rules.fields.at("detection_faces")));
        const auto supportStrength = Number(rules.fields.at("support_minimum_strength"));
        const auto supportOrganisation = Number(rules.fields.at("support_minimum_organisation"));
        const auto divisor = Number(rules.fields.at("suppression_divisor"));
        Require(fixedScale == 1000 && faces > 0 && divisor == 10 && supportStrength >= 0.01 && supportOrganisation >= 0.01,
            "fixture requires the reviewed fixed-point underground rule");
        const auto streamId = kernel::StableRngStreamId("dillen.events.effects");
        const auto* initialStream = fixture.world.RngStreams().Find(streamId);
        Require(initialStream != nullptr, "actual effect RNG stream is missing");
        const auto stream = *initialStream;
        auto predictedCursor = stream.drawCount;
        static_cast<void>(Sample(stream, faces, predictedCursor));
        const auto neighborRoll = Sample(stream, 3, predictedCursor);

        std::vector<Entity> land;
        for (const auto province : inspector.Entities("dillen.map.region"))
            if (!retainedHeadquartersLocations.count(province)
                && fixture.Field(province, "dillen.map.geography", "is_sea") == Value(std::int64_t{0})
                && Integer(fixture.Field(province, "dillen.map.geography", "source_id")) > 0
                && fixture.Related(province, "dillen.country.capital_region", true).empty()) land.push_back(province);
        const auto sourceId = [&](Entity province) { return Integer(fixture.Field(province, "dillen.map.geography", "source_id")); };
        std::sort(land.begin(), land.end(), [&](Entity left, Entity right) { return sourceId(left) < sourceId(right); });
        std::array<Entity, 3> neighbors{};
        Entity smallestLegal, otherLegal;
        for (std::size_t position = 1; position + 3 < land.size(); ++position)
        {
            if (!(land[position + 2] < land[position])) continue;
            smallestLegal = land[position]; otherLegal = land[position + 2];
            const auto invalid = land[neighborRoll == 0 ? position - 1 : neighborRoll == 1 ? position + 1 : position + 3];
            neighbors = {smallestLegal, otherLegal, invalid};
            std::sort(neighbors.begin(), neighbors.end(), [&](Entity left, Entity right) { return sourceId(left) < sourceId(right); });
            break;
        }
        Require(smallestLegal && otherLegal, "no real source_id/hashed-id inversion for fallback oracle");
        Entity province;
        for (const auto candidate : land)
            if (std::find(neighbors.begin(), neighbors.end(), candidate) == neighbors.end()) { province = candidate; break; }
        Require(static_cast<bool>(province), "source province unavailable");
        const std::array<Entity, 4> sites{province, neighbors[0], neighbors[1], neighbors[2]};

        const auto clock = NativeWorldClockBinding();
        host::WorldClockReading reading;
        std::string clockMessage;
        Require(host::ReadWorldClock(fixture.runtime, clock, reading, clockMessage), clockMessage);
        const auto* calendarDefinition = session.StaticDefinitions().Find(reading.calendar);
        Require(calendarDefinition != nullptr, "calendar definition unavailable");
        kernel::FixedCalendar calendar;
        calendar.unitsPerDay = static_cast<std::uint64_t>(Integer(calendarDefinition->fields.at(clock.unitsPerDayField)));
        calendar.unitsPerTick = static_cast<std::uint64_t>(Integer(calendarDefinition->fields.at(clock.unitsPerTickField)));
        for (const auto& length : std::get<Value::List>(calendarDefinition->fields.at(clock.monthLengthsField).data))
            calendar.monthLengths.push_back(static_cast<std::uint64_t>(Integer(length)));
        std::uint64_t dateUnits = 0;
        Require(calendar.Encode(reading.date, dateUnits, clockMessage) && calendar.unitsPerTick > 0
            && calendar.unitsPerTick < calendar.unitsPerDay, "calendar boundary fixture: " + clockMessage);
        const auto day = static_cast<std::int64_t>(dateUnits / calendar.unitsPerDay) + 1;
        const auto setClock = [&](kernel::WorldTransaction& change, bool beforeBoundary) {
            fixture.Set(change, clock.entity, "dillen.world.clock", "origin_tick", Value(static_cast<std::int64_t>(fixture.world.Tick())));
            fixture.Set(change, clock.entity, "dillen.world.clock", "origin_units",
                Value(day * static_cast<std::int64_t>(calendar.unitsPerDay)
                    - (beforeBoundary ? static_cast<std::int64_t>(calendar.unitsPerTick) : 0)));
        };
        const auto setLevel = [&](kernel::WorldTransaction& change, Entity target, std::int64_t level) {
            auto levels = std::get<Value::Object>(fixture.Field(target, "dillen.map.buildings", "levels").data);
            levels["underground"] = Value(level);
            fixture.Set(change, target, "dillen.map.buildings", "levels", Value(std::move(levels)));
        };
        const auto moveFormation = [&](kernel::WorldTransaction& change, Entity target) {
            auto members = parts; members.push_back(formation);
            for (const auto member : members)
            {
                fixture.Clear(change, member, "dillen.force.location");
                fixture.Link(change, "dillen.force.location", member, target);
            }
        };
        const auto setRecord = [&](kernel::WorldTransaction& change, const std::string& mission, double strength) {
            fixture.Set(change, province, "dillen.map.underground", "record", Value(Value::Object{
                {"sponsor", Reference(sponsor, "dillen.country")}, {"mission", Value(mission)}, {"strength", Value(strength)},
                {"created_day", Value(day - 2)}, {"last_checked_day", Value(day - 1)}}));
        };
        kernel::WorldTransaction setup;
        setClock(setup, false);
        for (const auto existing : inspector.Entities("dillen.map.region"))
            if (NativeWorldInspector::Member(&fixture.Field(existing, "dillen.map.underground", "record"), "sponsor"))
                fixture.Set(setup, existing, "dillen.map.underground", "record", Value(Value::Object{}));
        std::set<kernel::RelationId> oldBorders;
        for (const auto site : sites)
        {
            const auto borderType = kernel::StableRelationTypeId("dillen.map.borders");
            for (const bool incoming : {false, true})
                for (const auto other : fixture.Related(site, "dillen.map.borders", incoming))
                    oldBorders.insert(kernel::StableRelationId(borderType, incoming ? other : site, incoming ? site : other));
            fixture.Clear(setup, site, "dillen.force.location", true);
            for (const auto* relation : {"dillen.country.owns_region", "dillen.country.controls_region", "dillen.rebel.controls_region"})
                fixture.Clear(setup, site, relation, true);
            fixture.Link(setup, "dillen.country.owns_region", sponsor, site);
            fixture.Link(setup, "dillen.country.controls_region", controller, site);
            setLevel(setup, site, site == province ? 1 : 0);
            for (const auto* field : {"record", "daily", "suppression", "last_spread", "work", "last_removal"})
                fixture.Set(setup, site, "dillen.map.underground", field, Value(Value::Object{}));
        }
        for (const auto identity : oldBorders) setup.commands.push_back(kernel::WorldCommand::RemoveRelation(identity));
        for (const auto neighbor : neighbors) fixture.Link(setup, "dillen.map.borders", province, neighbor);
        auto selections = std::get<Value::Object>(fixture.Field(controller, "dillen.country.occupation_policy", "selections").data);
        selections[std::get<std::string>(fixture.Field(sponsor, "dillen.country.identity", "source_tag").data)]
            = Value(kernel::MakeStaticDefinitionReference(policy.type, policy.id));
        fixture.Set(setup, controller, "dillen.country.occupation_policy", "selections", Value(std::move(selections)));
        setRecord(setup, "spread", 0.4);
        fixture.Apply(setup);
        kernel::WorldTransaction place;
        moveFormation(place, province);
        fixture.Apply(place);
        for (const auto& entry : organisationPrograms)
        {
            invoke(entry.second, controller, normalPolicy, "actual-OOB-organisation-" + entry.first);
            const auto& inputs = Member(fixture.Field(controller, "dillen.country.production", "unit_inputs"), entry.first);
            Require(Member(Member(inputs, "organisation"), "complete") == Value(true),
                "actual country organisation producer incomplete for " + entry.first);
        }
        for (const auto part : parts)
        {
            sourceValues.emplace(part, fixture.Field(part, "dillen.force.node", "values"));
            sourceHistory.emplace(part, fixture.Field(part, "dillen.source.initialization", "history"));
            const auto* reserve = NativeWorldInspector::Member(&sourceValues.at(part), "is_reserve");
            Require(reserve && std::holds_alternative<bool>(reserve->data),
                "actual initialize_military did not produce is_reserve: unit=" + std::to_string(part.value));
            const auto strength = fixture.Field(part, "dillen.force.military", "strength");
            const auto organisation = fixture.Field(part, "dillen.force.military", "organisation");
            invoke(refreshFinal, part, normalPolicy, "actual-OOB-final");
            Require(fixture.Field(part, "dillen.force.military", "paid_effective_ready") == Value(true),
                "actual historical final producer incomplete: unit=" + std::to_string(part.value) + " status="
                + NativeWorldInspector::Text(&fixture.Field(part, "dillen.force.military", "paid_effective_status")));
            Require(fixture.Field(part, "dillen.force.node", "values") == sourceValues.at(part)
                && fixture.Field(part, "dillen.source.initialization", "history") == sourceHistory.at(part)
                && fixture.Field(part, "dillen.force.military", "strength") == strength
                && fixture.Field(part, "dillen.force.military", "organisation") == organisation,
                "final attribute projection rewrote OOB components, history or current military values");
            sourceAttributes.emplace(part, fixture.Field(part, "dillen.force.military", "paid_attributes"));
            sourceEffective.emplace(part, fixture.Field(part, "dillen.force.military", "paid_effective_attributes"));
        }
        const auto realBase = fixture.Save();

        const auto suppressionOracle = [&]() {
            std::int64_t strength = 0, maximum = 0, suppression = 0;
            for (const auto part : parts)
            {
                const auto current = Number(fixture.Field(part, "dillen.force.military", "strength"));
                const auto& attributes = fixture.Field(part, "dillen.force.military", "paid_attributes");
                strength += static_cast<std::int64_t>(std::llround(current * fixedScale));
                maximum += static_cast<std::int64_t>(std::llround(Number(Member(
                    fixture.Field(part, "dillen.force.military", "paid_effective_attributes"), "max_strength")) * fixedScale));
                if (Number(Member(attributes, "combat_width")) > 0 || (current >= supportStrength
                    && Number(fixture.Field(part, "dillen.force.military", "organisation")) >= supportOrganisation))
                    suppression += static_cast<std::int64_t>(std::llround(Number(Member(attributes, "suppression")) * fixedScale));
            }
            Require(maximum > 0, "real effective maximum is unavailable");
            const auto ratio = strength * fixedScale / maximum;
            const auto contribution = ratio * suppression / fixedScale;
            return Stored(static_cast<double>(contribution / static_cast<std::int64_t>(divisor)) / fixedScale);
        };
        const auto verifySuppression = [&](double expected, std::size_t expectedFormations) {
            const auto& result = fixture.Field(province, "dillen.map.underground", "suppression");
            Equal(Number(Member(result, "value")), expected, "suppression oracle");
            std::set<Entity> seenFormations, seenParts;
            for (const auto& garrison : std::get<Value::List>(Member(result, "garrisons").data))
                for (const auto& entry : std::get<Value::List>(Member(garrison, "formations").data))
                {
                    Require(seenFormations.insert(Referenced(Member(entry, "formation"))).second, "formation counted twice");
                    for (const auto& child : std::get<Value::List>(Member(entry, "parts").data))
                    {
                        const auto part = Referenced(Member(child, "part"));
                        Require(seenParts.insert(part).second, "leaf counted twice");
                        Require(Member(child, "definition") == fixture.Field(part, "dillen.force.military", "paid_definition")
                            && Member(child, "components") == fixture.Field(part, "dillen.force.military", "paid_components"),
                            "suppression source lost Definition/paid-component identity");
                        Equal(Number(Member(child, "strength")), Number(fixture.Field(part, "dillen.force.military", "strength")), "trace strength");
                        Equal(Number(Member(child, "organisation")), Number(fixture.Field(part, "dillen.force.military", "organisation")), "trace organisation");
                    }
                }
            Require(seenFormations.size() == expectedFormations
                && seenParts.size() == (expectedFormations ? parts.size() : 0), "wrong garrison/leaf membership");
        };
        const auto expectedReal = suppressionOracle();
        Require(expectedReal > 0, "selected actual OOB has no nonzero effective suppression");
        const auto originalStreams = fixture.world.RngStreams().All();
        invoke(suppress, province, normalPolicy, "actual-OOB-suppression");
        verifySuppression(expectedReal, 1);
        CheckStreams(fixture, originalStreams, stream.drawCount);
        const auto realSuppressed = fixture.Save();
        fixture.Load(realBase);
        invoke(suppress, province, normalPolicy, "actual-OOB-suppression-reload");
        Require(fixture.Save() == realSuppressed, "real-source suppression replay differs");
        for (const auto part : parts)
            Require(fixture.Field(part, "dillen.force.military", "paid_attributes") == sourceAttributes.at(part)
                && fixture.Field(part, "dillen.force.military", "paid_effective_attributes") == sourceEffective.at(part),
                "suppression modified its actual upstream attributes");
        output << "ROUND9 UNDERGROUND ACTUAL INPUTS PASS formation=" << formation.value << " parts=" << parts.size()
            << " suppression=" << expectedReal << "; real OOB refresh; explicit cloned control/adjacency fixture, not historical garrison layout\n" << std::flush;

        fixture.Load(realBase);
        kernel::WorldTransaction neighborPlacement;
        moveFormation(neighborPlacement, neighbors[0]);
        fixture.Apply(neighborPlacement);
        invoke(suppress, province, normalPolicy, "same-controller-neighbor");
        verifySuppression(expectedReal, 1);
        kernel::WorldTransaction excludeNeighbor;
        fixture.Clear(excludeNeighbor, neighbors[0], "dillen.country.controls_region", true);
        fixture.Link(excludeNeighbor, "dillen.country.controls_region", sponsor, neighbors[0]);
        fixture.Apply(excludeNeighbor);
        invoke(suppress, province, normalPolicy, "other-controller-neighbor");
        verifySuppression(0, 0);

        fixture.Load(realBase);
        const auto formulaPart = parts.front();
        const auto setFormula = [&](kernel::WorldTransaction& change, double strength, double organisation, double suppression) {
            for (const auto part : parts)
            {
                auto attributes = std::get<Value::Object>(fixture.Field(part, "dillen.force.military", "paid_attributes").data);
                attributes["combat_width"] = Value(0.0);
                attributes["suppression"] = Value(part == formulaPart ? suppression : 0.0);
                fixture.Set(change, part, "dillen.force.military", "paid_attributes", Value(std::move(attributes)));
                fixture.Set(change, part, "dillen.force.military", "strength", Value(part == formulaPart ? strength : 0.0));
                fixture.Set(change, part, "dillen.force.military", "organisation", Value(part == formulaPart ? organisation : 0.0));
            }
        };
        double combinedMaximum = 0;
        for (const auto part : parts)
            combinedMaximum += Number(Member(fixture.Field(part, "dillen.force.military", "paid_effective_attributes"), "max_strength"));
        const std::array<std::pair<double, double>, 3> supportCases{{
            {supportStrength, supportOrganisation}, {supportStrength - 0.01, supportOrganisation},
            {supportStrength, supportOrganisation - 0.01}}};
        for (std::size_t index = 0; index < supportCases.size(); ++index)
        {
            fixture.Load(realBase);
            kernel::WorldTransaction formula;
            setFormula(formula, supportCases[index].first, supportCases[index].second, 100.0);
            fixture.Apply(formula);
            const auto expected = suppressionOracle();
            invoke(suppress, province, normalPolicy, "explicit-support-formula-" + std::to_string(index));
            verifySuppression(expected, 1);
            double includedSuppression = 0;
            for (const auto& garrison : std::get<Value::List>(Member(
                fixture.Field(province, "dillen.map.underground", "suppression"), "garrisons").data))
                for (const auto& entry : std::get<Value::List>(Member(garrison, "formations").data))
                    includedSuppression += Number(Member(entry, "suppression"));
            Equal(includedSuppression, index == 0 ? 100.0 : 0.0, "support inclusion before strength scaling");
        }
        output << "ROUND9 UNDERGROUND SUPPORT FORMULA PASS: explicit overridden width/suppression/current-value fixtures; not upstream attribute-production acceptance\n" << std::flush;

        fixture.Load(realBase);
        kernel::WorldTransaction missingAttribute;
        auto broken = std::get<Value::Object>(fixture.Field(formulaPart, "dillen.force.military", "paid_attributes").data);
        broken.erase("suppression");
        fixture.Set(missingAttribute, formulaPart, "dillen.force.military", "paid_attributes", Value(std::move(broken)));
        fixture.Apply(missingAttribute);
        const auto missingBefore = fixture.Save();
        Require(!fixture.Execute(suppress, province, normalPolicy) && fixture.Save() == missingBefore,
            "missing actual suppression input was silently accepted or partially committed");

        fixture.Load(realBase);
        kernel::WorldTransaction emptyGarrison;
        auto moving = parts; moving.push_back(formation);
        for (const auto unit : moving) fixture.Clear(emptyGarrison, unit, "dillen.force.location");
        fixture.Apply(emptyGarrison);
        const auto branchBase = fixture.Save();
        const auto tick = [&](const std::string& label, bool expectSuccess = true) {
            std::uint64_t completed = 0;
            std::string message;
            Require(host::AdvanceWorldClock(fixture.runtime, clock, 1, completed, message) && completed == 1,
                label + ": scheduler rejected tick: " + message);
            const runtime::AlgorithmInvocationResult* selected = nullptr;
            for (const auto& invocation : fixture.runtime.LastTickAlgorithms().invocations)
            {
                Require(invocation.algorithm == algorithm && !selected, "unexpected/duplicate tick consumer in isolated fixture");
                selected = &invocation;
            }
            Require(selected != nullptr, "underground scheduler invocation missing");
            output << "ROUND9 UNDERGROUND TICK " << label << " instructions=" << selected->budget.instructionsConsumed
                << " limit=" << descriptor->executionPolicy.instructionBudget << " accepted=" << static_cast<bool>(*selected)
                << " source_line=" << selected->sourceSpan.begin.line << '\n' << std::flush;
            Require(static_cast<bool>(*selected) == expectSuccess,
                label + ": " + selected->message);
            Require(selected->budget.instructionsConsumed <= descriptor->executionPolicy.instructionBudget,
                "scheduler exceeded original underground budget");
        };
        const auto growthOracle = [&](double before, double level) {
            const auto support = Number(policy.fields.at("local_partisan_support"));
            const auto factor = Stored(Number(rules.fields.at("partisan_support_scale")) * support);
            const auto factorFixed = static_cast<std::int64_t>(std::trunc(factor * fixedScale));
            const auto unrounded = Stored(Number(rules.fields.at("strength_gain")) * (1.0 + static_cast<double>(factorFixed) / fixedScale));
            const auto growthFixed = static_cast<std::int64_t>(std::trunc(unrounded * fixedScale));
            return Stored(std::min(before + static_cast<double>(growthFixed) / fixedScale, level));
        };
        fixture.Load(realBase);
        kernel::WorldTransaction realBoundary;
        setClock(realBoundary, true);
        fixture.Apply(realBoundary);
        const auto realDayBefore = fixture.Save();
        const auto realDayStreams = fixture.world.RngStreams().All();
        auto realDayCursor = stream.drawCount;
        const auto realDayRoll = Sample(stream, faces, realDayCursor);
        const auto detectionValue = Stored(std::floor(expectedReal * Number(rules.fields.at("detection_chance")) * fixedScale) / fixedScale);
        auto realThreshold = static_cast<std::int64_t>(std::floor(detectionValue));
        const auto fraction = detectionValue - static_cast<double>(realThreshold);
        if (fraction > 0.5 || (fraction == 0.5 && realThreshold % 2 != 0)) ++realThreshold;
        const bool realDetected = static_cast<std::int64_t>(realDayRoll) < realThreshold;
        tick("actual-OOB-nonzero-daily");
        verifySuppression(expectedReal, 1);
        const auto& realDaily = fixture.Field(province, "dillen.map.underground", "daily");
        Require(Member(realDaily, "processed") == Value(true)
            && Integer(Member(realDaily, "detection_roll")) == static_cast<std::int64_t>(realDayRoll)
            && Integer(Member(realDaily, "detection_threshold")) == realThreshold,
            "nonzero garrison did not reach the daily detection consumer");
        Equal(Number(Member(realDaily, "suppression")), expectedReal, "real daily suppression");
        Equal(Number(Member(realDaily, "strength_after")), growthOracle(0.4, 1.0), "real daily growth");
        const auto& realDayRecord = fixture.Field(province, "dillen.map.underground", "record");
        if (realDetected)
            Require(std::get<Value::Object>(realDayRecord.data).empty()
                && fixture.Field(province, "dillen.map.underground", "status") == Value("detected"), "real detection result disagrees with RNG");
        else
            Require(Integer(Member(realDayRecord, "last_processed_day")) == day
                && Integer(Member(realDayRecord, "last_checked_day")) == day, "nonzero garrison skipped real growth bookkeeping");
        CheckStreams(fixture, realDayStreams, realDayCursor);
        const auto realDayAfter = fixture.Save();
        fixture.Load(realDayBefore);
        tick("actual-OOB-nonzero-daily-reload");
        Require(fixture.Save() == realDayAfter, "actual nonzero daily path diverged after reload");
        output << "ROUND9 UNDERGROUND ACTUAL DAILY PASS suppression=" << expectedReal << " threshold=" << realThreshold
            << " roll=" << realDayRoll << " detected=" << realDetected << '\n' << std::flush;

        for (const auto* scenario : {"growth", "legal-first", "numeric-fallback", "no-legal", "no-neighbors"})
        {
            fixture.Load(branchBase);
            const std::string label(scenario);
            const bool spread = label != "growth";
            kernel::WorldTransaction configure;
            setClock(configure, true);
            setRecord(configure, "spread", spread ? 1.0 : 0.4);
            setLevel(configure, province, spread ? 2 : 1);
            if (label == "numeric-fallback") setLevel(configure, neighbors.at(neighborRoll), 1);
            if (label == "no-legal") for (const auto neighbor : neighbors) setLevel(configure, neighbor, 1);
            if (label == "no-neighbors") fixture.Clear(configure, province, "dillen.map.borders");
            fixture.Apply(configure);
            const auto before = fixture.Save();
            const auto streams = fixture.world.RngStreams().All();
            auto cursor = stream.drawCount;
            const auto expectedRoll = Sample(stream, faces, cursor);
            std::uint64_t expectedNeighbor = 0;
            if (spread && label != "no-neighbors") expectedNeighbor = Sample(stream, 3, cursor);
            tick(label);
            const auto& daily = fixture.Field(province, "dillen.map.underground", "daily");
            Require(Member(daily, "processed") == Value(true) && Integer(Member(daily, "day")) == day
                && Integer(Member(daily, "detection_roll")) == static_cast<std::int64_t>(expectedRoll)
                && Integer(Member(daily, "detection_threshold")) == 0, "daily did not consume the real empty-garrison production path");
            const auto grown = growthOracle(spread ? 1.0 : 0.4, spread ? 2.0 : 1.0);
            Equal(Number(Member(daily, "strength_after")), grown, "growth before expansion");
            const bool committed = label == "legal-first" || label == "numeric-fallback";
            const auto& record = fixture.Field(province, "dillen.map.underground", "record");
            Equal(Number(Member(record, "strength")), Stored(grown - (committed ? Number(rules.fields.at("spawn_underground_limit")) : 0.0)),
                "source strength/cost conservation");
            Require(Integer(Member(record, "last_checked_day")) == day && Integer(Member(record, "last_processed_day")) == day,
                "old scheduler stole the production day or failed to mark it");
            if (spread)
            {
                const auto& receipt = fixture.Field(province, "dillen.map.underground", "last_spread");
                const auto& attempt = Member(receipt, "attempt");
                Require(Member(receipt, "committed") == Value(committed), "wrong spread commit status");
                if (label != "no-neighbors")
                    Require(Integer(Member(attempt, "first_source_id")) == sourceId(neighbors.at(expectedNeighbor)),
                        "random neighbor ordinal was not mapped by numeric source_id");
                if (committed)
                {
                    const auto target = label == "numeric-fallback" ? smallestLegal : neighbors.at(expectedNeighbor);
                    Require(Referenced(Member(receipt, "destination")) == target
                        && Member(attempt, "selection") == Value(label == "numeric-fallback" ? "source_id_fallback" : "random_neighbor"),
                        "random-first/fallback target disagrees with independent numeric-ID oracle");
                    const auto& destination = fixture.Field(target, "dillen.map.underground", "record");
                    Require(Integer(Member(fixture.Field(target, "dillen.map.buildings", "levels"), "underground")) == 1
                        && Member(destination, "sponsor") == Reference(sponsor, "dillen.country")
                        && Member(destination, "mission") == Value("spread")
                        && Integer(Member(destination, "last_checked_day")) == day
                        && !NativeWorldInspector::Member(&destination, "last_processed_day")
                        && std::get<Value::Object>(fixture.Field(target, "dillen.map.underground", "daily").data).empty(),
                        "new target was processed again in its creation day");
                    Equal(Number(Member(destination, "strength")), std::min(Number(rules.fields.at("spread_strength")), 1.0), "destination strength");
                }
                else Require(Member(attempt, "selection") == Value(label == "no-neighbors" ? "no_neighbors" : "no_legal_neighbor"),
                    "empty fallback reason missing");
            }
            CheckStreams(fixture, streams, cursor);
            const auto after = fixture.Save();
            fixture.Load(before);
            tick(label + "-reload");
            Require(fixture.Save() == after, "scheduler/RNG/save continuation diverged: " + label);
            std::map<Entity, Value> records;
            for (const auto site : sites) records.emplace(site, fixture.Field(site, "dillen.map.underground", "record"));
            tick(label + "-same-day");
            for (const auto site : sites) Require(fixture.Field(site, "dillen.map.underground", "record") == records.at(site), "same-day tick changed record");
            CheckStreams(fixture, streams, cursor);
            kernel::WorldTransaction repeatBoundary;
            setClock(repeatBoundary, true);
            fixture.Apply(repeatBoundary);
            tick(label + "-repeated-same-date-boundary");
            for (const auto site : sites) Require(fixture.Field(site, "dillen.map.underground", "record") == records.at(site),
                "same-date boundary reprocessed source or newborn target");
            CheckStreams(fixture, streams, cursor);
            output << "ROUND9 UNDERGROUND CASE PASS " << label << " initial_roll=" << expectedRoll << " final_draw_count=" << cursor << '\n' << std::flush;
        }

        fixture.Load(realBase);
        kernel::WorldTransaction detection;
        setFormula(detection, combinedMaximum, supportOrganisation, static_cast<double>(faces) * divisor / Number(rules.fields.at("detection_chance")));
        for (const auto part : parts)
            fixture.Set(detection, part, "dillen.force.military", "strength",
                Value(Number(Member(fixture.Field(part, "dillen.force.military", "paid_effective_attributes"), "max_strength"))));
        setClock(detection, true);
        fixture.Apply(detection);
        const auto detectionBefore = fixture.Save();
        const auto detectionStreams = fixture.world.RngStreams().All();
        auto detectionCursor = stream.drawCount;
        const auto expectedDetectionRoll = Sample(stream, faces, detectionCursor);
        tick("explicit-detection-formula");
        Require(std::get<Value::Object>(fixture.Field(province, "dillen.map.underground", "record").data).empty()
            && Integer(Member(fixture.Field(province, "dillen.map.buildings", "levels"), "underground")) == 0
            && fixture.Field(province, "dillen.map.underground", "status") == Value("detected"), "guaranteed detection did not remove source");
        const auto& removal = fixture.Field(province, "dillen.map.underground", "last_removal");
        Require(Integer(Member(Member(removal, "daily"), "detection_roll")) == static_cast<std::int64_t>(expectedDetectionRoll)
            && Integer(Member(Member(removal, "daily"), "detection_threshold")) >= static_cast<std::int64_t>(faces),
            "detection ignored actual calculated threshold/roll");
        CheckStreams(fixture, detectionStreams, detectionCursor);
        const auto detected = fixture.Save();
        fixture.Load(detectionBefore);
        tick("explicit-detection-formula-reload");
        Require(fixture.Save() == detected, "detection cleanup continuation diverged");

        fixture.Load(branchBase);
        kernel::WorldTransaction rollbackSetup;
        setRecord(rollbackSetup, "spread", 1.0);
        setLevel(rollbackSetup, province, 2);
        fixture.Apply(rollbackSetup);
        const auto rollbackBefore = fixture.Save();
        const auto successful = invoke(grow, province, normalPolicy, "atomic-spread-reference");
        Require(successful.budget.instructionsConsumed > 1, "insufficient work for late budget failure");
        fixture.Load(rollbackBefore);
        auto limited = normalPolicy;
        limited.instructionBudget = static_cast<std::uint32_t>(successful.budget.instructionsConsumed - 1);
        const auto exhausted = fixture.Execute(grow, province, limited);
        Require(!exhausted && exhausted.budget.status == runtime::AlgorithmBudgetStatus::InstructionBudgetExceeded
            && fixture.Save() == rollbackBefore, "late budget failure leaked RNG, target or source writes");
        const auto rejectedTail = fixture.Execute(failAfterDraw, province, normalPolicy);
        Require(!rejectedTail && rejectedTail.budget.status != runtime::AlgorithmBudgetStatus::InstructionBudgetExceeded
            && rejectedTail.budget.instructionsConsumed >= successful.budget.instructionsConsumed
            && fixture.Save() == rollbackBefore, "required-trigger tail failed to roll back prior random spread");
        const auto replay = invoke(grow, province, normalPolicy, "rollback-recovery");
        Require(replay.budget.instructionsConsumed == successful.budget.instructionsConsumed, "rollback changed deterministic execution work");
        const auto replayBytes = fixture.Save();
        fixture.Load(rollbackBefore);
        invoke(grow, province, normalPolicy, "rollback-reload");
        Require(fixture.Save() == replayBytes, "RNG continuation changed after rollback/reload");

        fixture.Load(branchBase);
        kernel::WorldTransaction invalidMission;
        setRecord(invalidMission, "unrecognized_mission", 0.4);
        fixture.Apply(invalidMission);
        const auto invalidBefore = fixture.Save();
        Require(!fixture.Execute(grow, province, normalPolicy) && fixture.Save() == invalidBefore,
            "direct day producer accepted an unknown record mission");
        kernel::WorldTransaction invalidBoundary;
        setClock(invalidBoundary, true);
        fixture.Apply(invalidBoundary);
        const auto invalidRecord = fixture.Field(province, "dillen.map.underground", "record");
        const auto invalidStreams = fixture.world.RngStreams().All();
        tick("unknown-mission", false);
        Require(fixture.Field(province, "dillen.map.underground", "record") == invalidRecord,
            "failed mission validation altered source state");
        CheckStreams(fixture, invalidStreams, stream.drawCount);
        Require(fixture.Save(session.Runtime()) == liveBefore, "acceptance mutated the live GUI session");
        output << "ROUND9 UNDERGROUND ACCEPTANCE PASS: actual OOB producer/suppression, neighbor exclusion, separately labelled support/detection formula fixtures, "
            "growth, random-first and numeric fallback, empty candidates, actual isolated scheduler at original 1048576 budget, "
            "new-target day protection, late RNG rollback and byte-identical replay. Not full-world scheduler coexistence, rebel spawn or radar acceptance.\n" << std::flush;
    }
    catch (...)
    {
        Require(fixture.Save(session.Runtime()) == liveBefore, "failed acceptance mutated the live GUI session");
        throw;
    }
}

}
