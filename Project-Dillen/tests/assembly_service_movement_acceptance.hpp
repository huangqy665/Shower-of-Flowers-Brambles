#pragma once

#include <algorithm>
#include <cmath>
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
#include "runtime_persistence.hpp"
#include "standalone_session.hpp"

namespace dillen::tests::assembly_service {

using Entity = kernel::EntityId;
using Value = kernel::MechanismValue;
using Integer = std::int64_t;

inline void Require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
}

struct Deployment
{
    Entity country{};
    Entity unit{};
    Entity origin{};
    Entity destination{};
    double speed = 0.0;
    double distance = 0.0;
    double range = 0.0;
    bool temporaryAirfield = false;
};

struct SelectionTrace
{
    struct Gate
    {
        std::size_t checked{};
        std::size_t passed{};
        Entity unit{};
        Entity member{};
    };

    std::map<std::string, Gate> gates;
    std::size_t nodes{};
    std::size_t missingBase{};

    bool Pass(const char* stage, bool condition, Entity unit = {}, Entity member = {})
    {
        auto& gate = gates[stage];
        ++gate.checked;
        if (condition) ++gate.passed;
        else if (!gate.unit.value)
        {
            gate.unit = unit;
            gate.member = member;
        }
        return condition;
    }
};

struct Scenario
{
    runtime::KernelRuntime& engine;
    const kernel::AlgorithmExecutionPolicy& policy;
    const kernel::AlgorithmExecutionPolicy& commandPolicy;

    static constexpr const char* geography = "dillen.map.geography";
    static constexpr const char* movement = "dillen.force.movement";
    static constexpr const char* transport = "dillen.force.transport";
    static constexpr const char* location = "dillen.force.location";
    static constexpr const char* base = "dillen.force.base";
    static constexpr const char* control = "dillen.country.controls_region";

    const Value* FindField(Entity subject, const char* type, const char* name) const
    {
        const auto component = kernel::StableComponentTypeId(type);
        const auto slot = engine.Catalog().ResolveComponentFieldSlot(component, 1, name);
        return slot ? engine.Query().Components().FindField(subject, component, *slot) : nullptr;
    }

    template<typename Type>
    const Type& Field(Entity subject, const char* type, const char* name) const
    {
        const auto* value = FindField(subject, type, name);
        const auto* result = value ? std::get_if<Type>(&value->data) : nullptr;
        Require(result != nullptr, std::string(type) + "." + name + " missing on " + std::to_string(subject.value));
        return *result;
    }

    std::vector<Entity> Related(Entity subject, const char* name, bool incoming = false) const
    {
        const auto type = kernel::StableRelationTypeId(name);
        const auto& relations = engine.Query().Relations();
        const auto& edges = incoming ? relations.Incoming(type, subject) : relations.Outgoing(type, subject);
        std::vector<Entity> result;
        for (const auto link : edges)
        {
            const auto* edge = relations.Find(link);
            Require(edge != nullptr, name);
            result.push_back(incoming ? edge->source : edge->target);
        }
        return result;
    }

    kernel::MechanismReference Reference(Entity subject) const
    {
        const auto* record = engine.Query().Entities().Find(subject);
        Require(record != nullptr, "missing entity " + std::to_string(subject.value));
        return {kernel::MechanismReferenceKind::Entity, record->type.value, subject.value};
    }

    void CheckClock(Entity world) const
    {
        const auto& reference = Field<kernel::MechanismReference>(world, "dillen.world.clock", "calendar");
        const kernel::StaticDefinitionId calendar{reference.value};
        const auto slot = engine.Catalog().ResolveStaticDefinitionFieldSlot(calendar, "units_per_tick");
        const auto* units = slot ? engine.Catalog().FindStaticDefinitionValue(calendar, *slot) : nullptr;
        Require(units && *units == Value(Integer{1}), "expected one calendar hour per tick");
    }

    bool Built(Entity region, const char* facility) const
    {
        const auto* level = Field<Value::Object>(region, "dillen.map.buildings", "levels").get(facility);
        return level && std::get<Integer>(level->data) > 0;
    }

    double Distance(Entity origin, Entity destination) const
    {
        const auto horizontal = std::abs(Field<double>(origin, geography, "center_x")
            - Field<double>(destination, geography, "center_x"));
        return std::hypot(std::min(horizontal, Field<double>(origin, geography, "wrap_width") - horizontal),
            Field<double>(origin, geography, "center_y") - Field<double>(destination, geography, "center_y"));
    }

    static std::string Describe(const Value* value)
    {
        if (!value) return "missing";
        if (const auto* number = std::get_if<double>(&value->data)) return std::to_string(*number);
        if (const auto* integer = std::get_if<Integer>(&value->data)) return std::to_string(*integer);
        if (const auto* flag = std::get_if<bool>(&value->data)) return *flag ? "yes" : "no";
        if (const auto* text = std::get_if<std::string>(&value->data)) return *text;
        return "unexpected_type";
    }

    void Sample(const std::string& stage, Entity unit, Entity member, bool naval) const
    {
        const auto positions = Related(unit, location);
        const auto bases = Related(unit, base);
        std::cout << "ASSEMBLY_SERVICE_MOVEMENT_SAMPLE gate=" << stage << " unit=" << unit.value
            << " kind=" << Field<std::string>(unit, "dillen.force.node", "kind")
            << " status=" << Field<std::string>(unit, movement, "status")
            << " mission=" << Field<std::string>(unit, transport, "mission")
            << " locations=" << positions.size() << " bases=" << bases.size();
        if (!bases.empty()) std::cout << " base=" << Field<Integer>(bases.front(), geography, "source_id");
        if (!positions.empty())
        {
            const auto origin = positions.front();
            const auto outlets = Related(origin, "dillen.map.port_sea");
            std::cout << " location=" << Field<Integer>(origin, geography, "source_id")
                << " is_sea=" << Field<Integer>(origin, geography, "is_sea")
                << " positioned=" << Field<bool>(origin, geography, "has_position")
                << " level=" << Describe(Field<Value::Object>(origin, "dillen.map.buildings", "levels").get(
                    naval ? "naval_base" : "air_base"))
                << " port_sea=" << outlets.size();
            if (!outlets.empty()) std::cout << " outlet=" << Field<Integer>(outlets.front(), geography, "source_id")
                << " outlet_sea=" << Field<Integer>(outlets.front(), geography, "is_sea")
                << " outlet_positioned=" << Field<bool>(outlets.front(), geography, "has_position");
        }
        if (!member.value)
        {
            const auto parts = Related(unit, "dillen.force.parent", true);
            if (!parts.empty()) member = parts.front();
        }
        if (member.value)
        {
            const auto& actual = Field<Value::Object>(member, transport, "actual");
            std::cout << " member=" << member.value << " member_kind=" << Field<std::string>(member, "dillen.force.node", "kind")
                << " initialized=" << Field<bool>(member, "dillen.force.military", "initialized")
                << " strength=" << Describe(FindField(member, "dillen.force.military", "strength"))
                << " model=" << Describe(Field<Value::Object>(member, "dillen.force.node", "values").get("historical_model"))
                << " profile=" << Field<std::string>(member, transport, "profile_source")
                << " actual_keys=" << actual.size();
            for (const auto* key : {"maximum_speed", "maximum_speed_status", "range", "range_status"})
                std::cout << ' ' << key << '=' << Describe(actual.get(key));
        }
        std::cout << std::endl;
    }

    void Report(const SelectionTrace& trace, bool naval, bool early) const
    {
        const auto& relations = engine.Query().Relations();
        const auto& ports = relations.FindByType(kernel::StableRelationTypeId("dillen.map.port_sea"));
        std::cout << "ASSEMBLY_SERVICE_MOVEMENT_GATES service=" << (naval ? "navy" : "air")
            << " early=" << early << " port_sea=" << ports.size()
            << " locations=" << relations.FindByType(kernel::StableRelationTypeId(location)).size()
            << " bases=" << relations.FindByType(kernel::StableRelationTypeId(base)).size()
            << " nodes_seen=" << trace.nodes << " missing_base=" << trace.missingBase;
        if (naval && !ports.empty())
        {
            const auto* edge = relations.Find(ports.front());
            Require(edge != nullptr, "missing indexed port_sea edge");
            std::cout << " port_example=" << Field<Integer>(edge->source, geography, "source_id")
                << ':' << Field<Integer>(edge->source, geography, "is_sea")
                << "->" << Field<Integer>(edge->target, geography, "source_id")
                << ':' << Field<Integer>(edge->target, geography, "is_sea");
        }
        for (const auto& [stage, gate] : trace.gates)
            std::cout << ' ' << stage << '=' << gate.passed << '/' << gate.checked;
        std::cout << std::endl;
        std::size_t samples = 0;
        for (const bool blocked : {true, false})
            for (const auto& [stage, gate] : trace.gates)
            {
                if (!gate.unit.value || (gate.passed == 0) != blocked) continue;
                Sample(stage, gate.unit, gate.member, naval);
                if (++samples == 3) return;
            }
    }

    bool ReadParts(Deployment& choice, bool naval, SelectionTrace& trace) const
    {
        const auto unit = choice.unit;
        const auto parts = Related(unit, "dillen.force.parent", true);
        if (!trace.Pass("has_parts", !parts.empty(), unit)) return false;
        for (const auto member : parts)
        {
            if (!trace.Pass("part_kind", Field<std::string>(member, "dillen.force.node", "kind")
                    == (naval ? "ship" : "wing"), unit, member)
                || !trace.Pass("part_initialized", Field<bool>(member, "dillen.force.military", "initialized"), unit, member)
                || !trace.Pass("part_strength", Field<double>(member, "dillen.force.military", "strength") > 0.0, unit, member))
                return false;
            const auto& actual = Field<Value::Object>(member, transport, "actual");
            const auto* speed = actual.get("maximum_speed");
            const auto* maximum = speed ? std::get_if<double>(&speed->data) : nullptr;
            if (!trace.Pass("part_actual", !actual.empty(), unit, member)
                || !trace.Pass("part_speed", maximum && *maximum > 0.0, unit, member)) return false;
            if (choice.speed == 0.0 || *maximum < choice.speed) choice.speed = *maximum;
            if (naval)
            {
                const auto* range = actual.get("range");
                const auto* radius = range ? std::get_if<double>(&range->data) : nullptr;
                if (!trace.Pass("part_range", radius && *radius > 0.0, unit, member)) return false;
                if (choice.range == 0.0 || *radius < choice.range) choice.range = *radius;
            }
        }
        choice.speed *= naval ? 0.5 : 0.3;
        return true;
    }

    enum class Route { SingleLeg, SurfaceSortie, NavalRebase };

    Deployment Select(const std::map<std::string, Entity>& countries, bool naval, Route route = Route::SingleLeg) const
    {
        SelectionTrace trace;
        Deployment best;
        for (const auto& entry : countries)
        {
            const auto country = entry.second;
            if (!trace.Pass("active", Field<bool>(country, "dillen.country.lifecycle", "active"))) continue;
            const auto nodes = Related(country, "dillen.country.force_node");
            if (!trace.Pass("has_forces", !nodes.empty())) continue;
            for (const auto unit : nodes)
            {
                ++trace.nodes;
                if (Field<std::string>(unit, "dillen.force.node", "kind") != (naval ? "navy" : "air")) continue;
                if (!trace.Pass("service_owner", Related(unit, "dillen.country.force_node", true)
                        == std::vector<Entity>{country}, unit)) continue;
                const auto positions = Related(unit, location);
                const auto bases = Related(unit, base);
                if (bases.empty()) ++trace.missingBase;
                if (!trace.Pass("location", positions.size() == 1, unit)) continue;
                const auto origin = positions.front();
                if (!trace.Pass("base_location", bases.empty() || bases == positions, unit)
                    || !trace.Pass("position", Field<bool>(origin, geography, "has_position"), unit)
                    || !trace.Pass("land", Field<Integer>(origin, geography, "is_sea") == 0, unit)
                    || !trace.Pass("controlled", Related(origin, control, true) == std::vector<Entity>{country}, unit)
                    || !trace.Pass("owned", Related(origin, "dillen.country.owns_region", true) == std::vector<Entity>{country}, unit)
                    || !trace.Pass("built", Built(origin, naval ? "naval_base" : "air_base"), unit)
                    || !trace.Pass("peaceful", Related(unit, "dillen.battle.member", true).empty(), unit)
                    || !trace.Pass("independent", Related(unit, "dillen.force.carried_by").empty(), unit)
                    || !trace.Pass("unloaded", Related(unit, "dillen.force.carried_by", true).empty(), unit)
                    || !trace.Pass("idle", Field<std::string>(unit, movement, "status") == "idle", unit)
                    || !trace.Pass("mission_none", Field<std::string>(unit, transport, "mission") == "none", unit)) continue;
                auto neighbors = Related(origin, naval ? "dillen.map.port_sea" : "dillen.map.borders");
                if (!naval)
                {
                    const auto inbound = Related(origin, "dillen.map.borders", true);
                    neighbors.insert(neighbors.end(), inbound.begin(), inbound.end());
                }
                Deployment candidate{country, unit, origin};
                const bool ready = trace.Pass("parts_ready", ReadParts(candidate, naval, trace), unit);
                if (route == Route::SurfaceSortie && (!ready || !SurfaceFleet(unit))) continue;
                if (!trace.Pass(naval ? "port_outlet" : "adjacent", !neighbors.empty(), unit)) continue;
                for (const auto destination : neighbors)
                {
                    if (destination == origin
                        || !trace.Pass("target_position", Field<bool>(destination, geography, "has_position"), unit)
                        || !trace.Pass("target_is_sea", Field<Integer>(destination, geography, "is_sea") == (naval ? 1 : 0), unit)
                        || !ready) continue;
                    if (route == Route::NavalRebase)
                    {
                        for (const auto port : Related(destination, "dillen.map.port_sea", true))
                        {
                            if (port == origin || !Field<bool>(port, geography, "has_position") || !Built(port, "naval_base")
                                || Related(port, control, true) != std::vector<Entity>{country}
                                || Related(port, "dillen.country.owns_region", true) != std::vector<Entity>{country}) continue;
                            candidate.destination = port;
                            candidate.distance = Distance(origin, destination) + Distance(destination, port);
                            if (candidate.distance <= 0.0 || std::floor(candidate.distance * 4.0) > candidate.range
                                || (best.unit.value && candidate.distance / candidate.speed >= best.distance / best.speed)) continue;
                            const auto arguments = Arguments(unit, {country, port});
                            if (Predicate("dillen.force.missions::naval_move", arguments)
                                && Predicate("dillen.force.missions::naval_rebase", arguments)) best = candidate;
                        }
                        continue;
                    }
                    if (!naval && !trace.Pass("target_friendly", Related(destination, control, true) == std::vector<Entity>{country}
                            && Related(destination, "dillen.country.owns_region", true) == std::vector<Entity>{country}, unit)) continue;
                    candidate.destination = destination;
                    candidate.temporaryAirfield = !naval && !Built(destination, "air_base");
                    if (candidate.temporaryAirfield && !trace.Pass("isolated", Related(destination, location, true).empty()
                            && Related(destination, "dillen.battle.field", true).empty(), unit)) continue;
                    candidate.distance = Distance(origin, destination);
                    if (!trace.Pass("distance", candidate.distance > 0.0, unit)
                        || (naval && !trace.Pass("in_range", std::floor(candidate.distance * 4.0) <= candidate.range, unit))
                        || !trace.Pass("short_leg", candidate.distance <= 4.0 * candidate.speed, unit)) continue;
                    if (!candidate.temporaryAirfield && candidate.distance <= candidate.speed)
                    {
                        Report(trace, naval, true);
                        return candidate;
                    }
                    if (!best.unit.value || (best.temporaryAirfield && !candidate.temporaryAirfield)
                        || (best.temporaryAirfield == candidate.temporaryAirfield
                            && candidate.distance / candidate.speed < best.distance / best.speed))
                        best = candidate;
                }
            }
        }
        Report(trace, naval, false);
        if (route == Route::NavalRebase) Require(best.unit.value != 0, "no opening fleet with two friendly ports on one sea");
        Require(best.unit.value != 0, naval ? "no short opening fleet sortie" : "no short opening air rebase");
        return best;
    }

    runtime::SemanticEffectArguments Arguments(Entity subject, std::initializer_list<Entity> roles) const
    {
        runtime::SemanticEffectArguments arguments;
        arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            Reference(subject).type, subject.value, {}};
        for (const auto role : roles)
            arguments.roles.push_back(std::vector<kernel::MechanismReference>{Reference(role)});
        return arguments;
    }

    bool Predicate(const char* name, const runtime::SemanticEffectArguments& arguments,
        std::optional<bool> expected = std::nullopt) const
    {
        const auto program = kernel::StableContextProgramId(name);
        const auto result = engine.QueryContextPredicate(program, kernel::StableContextPredicateId(program, "trigger"),
            arguments, policy);
        using Outcome = kernel::AlgorithmSemanticPredicateOutcome;
        if (expected)
            std::cout << "ASSEMBLY_SERVICE_MOVEMENT_TRIGGER name=" << name << " expected=" << *expected
                << " outcome=" << static_cast<int>(result.outcome) << std::endl;
        Require((result.outcome == Outcome::Match || result.outcome == Outcome::NoMatch)
            && (!expected || result.outcome == (*expected ? Outcome::Match : Outcome::NoMatch)),
            std::string(name) + " unexpected trigger " + std::to_string(static_cast<int>(result.outcome)) + " " + result.message);
        return result.outcome == Outcome::Match;
    }

    void Apply(const char* name, const runtime::SemanticEffectArguments& arguments) const
    {
        const auto revision = engine.Query().Revision();
        const auto result = engine.ApplyContextProgram(kernel::StableContextProgramId(name), std::nullopt,
            arguments, engine.Query().Tick(), commandPolicy);
        Require(result && engine.Query().Revision() > revision, std::string(name) + " commit failed "
            + result.precondition.message + " " + result.effects.message);
    }

    void PrepareAirfield(Entity site) const
    {
        const auto component = kernel::StableComponentTypeId("dillen.map.buildings");
        const auto slot = engine.Catalog().ResolveComponentFieldSlot(component, 1, "levels");
        Require(slot.has_value(), "missing building levels");
        auto levels = Field<Value::Object>(site, "dillen.map.buildings", "levels");
        levels["air_base"] = Value(Integer{1});
        kernel::WorldTransaction setup;
        setup.commands.push_back(kernel::WorldCommand::SetComponentField(site, component, *slot, Value(std::move(levels))));
        Require(engine.ApplyImmediate(setup, engine.Query().Tick()) && Built(site, "air_base"), "isolated airfield setup");
    }

    void AdvanceHour() const
    {
        const auto nextTick = engine.Query().Tick() + 1;
        const auto result = engine.RunTick(nextTick);
        const auto algorithm = kernel::StableAlgorithmId("dillen.force.movement.tick");
        std::size_t calls = 0;
        for (const auto& invocation : engine.LastTickAlgorithms().invocations)
        {
            if (invocation.algorithm != algorithm) continue;
            ++calls;
            Require(static_cast<bool>(invocation), "movement line=" + std::to_string(invocation.sourceSpan.begin.line)
                + " " + invocation.message);
        }
        Require(result && engine.Query().Tick() == nextTick && calls == 1, "expected one movement invocation per hour");
    }

    struct Flight
    {
        Entity country{};
        Entity unit{};
        Entity wing{};
        Entity station{};
        double speed{};
        double range{};
    };

    struct Airspace
    {
        Flight patrol;
        Flight watch;
        Entity zone{};
    };

    static constexpr const char* military = "dillen.force.military";
    static constexpr const char* mission = "dillen.force.sea_air_mission";
    static constexpr const char* combat = "dillen.force.sea_air_combat";

    const Value* DefinitionField(const kernel::MechanismReference& reference, const char* name) const
    {
        const kernel::StaticDefinitionId definition{reference.value};
        const auto slot = engine.Catalog().ResolveStaticDefinitionFieldSlot(definition, name);
        return slot ? engine.Catalog().FindStaticDefinitionValue(definition, *slot) : nullptr;
    }

    Flight SelectFlight(Entity country) const
    {
        Flight best;
        double attack = 0.0;
        SelectionTrace trace;
        for (const auto unit : Related(country, "dillen.country.force_node"))
        {
            if (Field<std::string>(unit, "dillen.force.node", "kind") != "air"
                || Field<std::string>(unit, movement, "status") != "idle"
                || Field<std::string>(unit, transport, "mission") != "none") continue;
            const auto wings = Related(unit, "dillen.force.parent", true);
            Deployment choice{country, unit};
            if (wings.size() != 1 || !ReadParts(choice, false, trace)) continue;
            const auto wing = wings.front();
            const auto& values = Field<Value::Object>(wing, "dillen.force.node", "values");
            if (!values.get("type") || !values.get("technology_components")) continue;
            const auto* rating = DefinitionField(std::get<kernel::MechanismReference>(values.at("type").data), "air_attack");
            const auto* radius = Field<Value::Object>(wing, transport, "actual").get("range");
            const auto* power = rating ? std::get_if<double>(&rating->data) : nullptr;
            const auto* range = radius ? std::get_if<double>(&radius->data) : nullptr;
            if (!power || !range || *power <= attack || *range <= 0.0
                || !Predicate("dillen.force.movement::air_ready", Arguments(unit, {country}))) continue;
            attack = *power;
            best = {country, unit, wing, {}, choice.speed, *range};
        }
        return best;
    }

    Airspace OpposingFlights(const std::map<std::string, Entity>& countries) const
    {
        std::map<std::uint64_t, Flight> candidates;
        for (const auto& entry : countries)
        {
            const auto country = entry.second;
            if (!Field<bool>(country, "dillen.country.lifecycle", "active")) continue;
            const auto flight = SelectFlight(country);
            if (flight.unit.value) candidates.emplace(country.value, flight);
        }
        const auto& relations = engine.Query().Relations();
        for (const auto link : relations.FindByType(kernel::StableRelationTypeId("dillen.map.borders")))
        {
            const auto* edge = relations.Find(link);
            Require(edge != nullptr, "missing border");
            const auto left = Related(edge->source, control, true);
            const auto right = Related(edge->target, control, true);
            if (left.size() != 1 || right.size() != 1 || left == right || !candidates.count(left.front().value)
                || !candidates.count(right.front().value)) continue;
            auto patrol = candidates.at(left.front().value);
            auto watch = candidates.at(right.front().value);
            const auto zone = edge->target;
            if (!Field<bool>(zone, geography, "has_position") || Field<Integer>(zone, geography, "is_sea") != 0
                || !Related(zone, location, true).empty() || !Related(zone, "dillen.battle.field", true).empty()) continue;
            const auto reachable = [&](const Flight& flight) {
                if (!Field<bool>(flight.station, geography, "has_position") || Field<Integer>(flight.station, geography, "is_sea") != 0)
                    return false;
                const auto distance = Distance(flight.station, zone);
                return distance > 0.0 && distance < flight.speed && std::floor(distance * 4.0) <= flight.range;
            };
            patrol.station = edge->source;
            if (!reachable(patrol) || Predicate("dillen.force.movement::sea_air_enemy", Arguments(watch.country, {patrol.country})))
                continue;
            for (const bool incoming : {false, true})
                for (const auto station : Related(zone, "dillen.map.borders", incoming))
                {
                    if (Related(station, control, true) != right) continue;
                    watch.station = station;
                    if (reachable(watch)) return {patrol, watch, zone};
                }
        }
        throw std::runtime_error("no adjacent air opponents; eligible countries=" + std::to_string(candidates.size()));
    }

    void CommitContact(kernel::WorldTransaction& setup, Entity world, Entity attacker, Entity defender) const
    {
        const auto definition = kernel::StableEntityDefinitionId(kernel::StableEntityTypeId("dillen.war"), "dillen.war.runtime");
        const auto sequence = kernel::StableComponentTypeId("dillen.world.instance_sequence");
        const auto slot = engine.Catalog().ResolveComponentFieldSlot(sequence, 1, "next");
        const auto ordinal = Field<Integer>(world, "dillen.world.instance_sequence", "next") + 1;
        const auto war = kernel::StableEntityId(definition, static_cast<std::uint64_t>(ordinal));
        Require(slot.has_value(), "missing instance sequence");
        setup.commands.push_back(kernel::WorldCommand::SetComponentField(world, sequence, *slot, Value(ordinal)));
        setup.commands.push_back(kernel::WorldCommand::InstantiateEntity(definition, static_cast<std::uint64_t>(ordinal)));
        setup.commands.push_back(kernel::WorldCommand::AddRelation(kernel::StableRelationTypeId("dillen.war.attacker"), war, attacker));
        setup.commands.push_back(kernel::WorldCommand::AddRelation(kernel::StableRelationTypeId("dillen.war.defender"), war, defender));
        const auto result = engine.ApplyImmediate(setup, engine.Query().Tick());
        Require(static_cast<bool>(result), "contact setup status=" + std::to_string(static_cast<int>(result.status))
            + " command=" + std::to_string(result.commandIndex));
        Predicate("dillen.force.movement::sea_air_enemy", Arguments(defender, {attacker}), true);
    }

    void PrepareContact(Entity world, const Flight& patrol, const Flight& watch) const
    {
        kernel::WorldTransaction setup;
        for (const auto* flight : {&patrol, &watch})
        {
            if (!Built(flight->station, "air_base")) PrepareAirfield(flight->station);
            for (const auto member : {flight->unit, flight->wing})
                for (const auto* relation : {location, base})
                {
                    const auto previous = Related(member, relation);
                    Require(previous.size() <= 1, "ambiguous opening air station");
                    if (!previous.empty() && previous.front() == flight->station) continue;
                    const auto type = kernel::StableRelationTypeId(relation);
                    if (!previous.empty()) setup.commands.push_back(kernel::WorldCommand::RemoveRelation(
                        kernel::StableRelationId(type, member, previous.front())));
                    setup.commands.push_back(kernel::WorldCommand::AddRelation(type, member, flight->station));
                }
        }
        CommitContact(setup, world, patrol.country, watch.country);
    }

    bool SurfaceFleet(Entity unit) const
    {
        const auto ships = Related(unit, "dillen.force.parent", true);
        if (ships.size() < 3 || ships.size() > 10) return false;
        for (const auto ship : ships)
        {
            const auto& values = Field<Value::Object>(ship, "dillen.force.node", "values");
            if (!values.get("type") || !values.get("technology_components")) return false;
            const auto& model = std::get<kernel::MechanismReference>(values.at("type").data);
            const auto* sub = DefinitionField(model, "is_sub");
            const auto* attack = DefinitionField(model, "sea_attack");
            if ((sub && *sub == Value(true)) || !attack || std::get<double>(attack->data) <= 0.0
                || !DefinitionField(model, "distance") || !DefinitionField(model, "visibility")
                || !DefinitionField(model, "surface_detection") || !DefinitionField(model, "hull")
                || Field<double>(ship, military, "organisation") < 1.0) return false;
        }
        return true;
    }

    void NavalContact(const std::map<std::string, Entity>& countries, Entity world) const
    {
        const auto sortie = Select(countries, true, Route::SurfaceSortie);
        auto opponents = countries;
        opponents.erase(Field<std::string>(sortie.country, "dillen.country.identity", "source_tag"));
        const auto enemy = Select(opponents, true, Route::SurfaceSortie);
        Require(enemy.country != sortie.country, "naval contact needs two countries");
        const auto zone = sortie.destination;
        const auto ships = Related(sortie.unit, "dillen.force.parent", true);
        const auto targets = Related(enemy.unit, "dillen.force.parent", true);
        kernel::WorldTransaction setup;
        const auto place = [&](Entity member) {
            const auto type = kernel::StableRelationTypeId(location);
            for (const auto previous : Related(member, location))
                setup.commands.push_back(kernel::WorldCommand::RemoveRelation(kernel::StableRelationId(type, member, previous)));
            setup.commands.push_back(kernel::WorldCommand::AddRelation(type, member, zone));
        };
        place(enemy.unit);
        for (const auto ship : targets) place(ship);
        const auto* intel = "dillen.force.intelligence";
        const auto type = kernel::StableComponentTypeId(intel);
        const auto slot = engine.Catalog().ResolveComponentFieldSlot(type, 1, "observations");
        const auto* day = DefinitionField(Field<kernel::MechanismReference>(world, "dillen.world.clock", "calendar"), "units_per_day");
        Require(slot && day && std::get<Integer>(day->data) > 0, "missing naval observation schema or clock");
        const auto expires = Field<Integer>(world, "dillen.world.clock", "origin_units") / std::get<Integer>(day->data) + 1;
        auto sightings = Field<Value::Object>(enemy.unit, intel, "observations");
        sightings[Field<std::string>(sortie.country, "dillen.country.identity", "source_tag")] = Value(Value::Object{
            {"observer", Value(Reference(sortie.country))}, {"level", Value(Integer{9})}, {"expires_day", Value(expires)}});
        setup.commands.push_back(kernel::WorldCommand::SetComponentField(enemy.unit, type, *slot, Value(std::move(sightings))));
        CommitContact(setup, world, sortie.country, enemy.country);
        Predicate("dillen.intelligence.sea::full_observation", Arguments(zone, {sortie.country}), true);
        std::cout << "ASSEMBLY_SERVICE_NAVAL_START discovery=fixture_full_observation fleet=" << sortie.unit.value
            << " enemy=" << enemy.unit.value << " sea=" << Field<Integer>(zone, geography, "source_id")
            << " ships=" << ships.size() << "/" << targets.size() << std::endl;
        Apply("dillen.force.missions::naval_move", Arguments(sortie.unit, {sortie.country, zone}));
        for (int step = 0; step < 4 && Related(sortie.unit, location) != std::vector<Entity>{zone}; ++step) AdvanceHour();
        const auto battles = Related(sortie.unit, "dillen.battle.member", true);
        Require(battles.size() == 1 && Related(enemy.unit, "dillen.battle.member", true) == battles,
            "naval sortie did not engage the observed fleet");
        const auto battle = battles.front();
        const auto* frame = "dillen.battle.sea_air";
        const auto* state = "dillen.battle.state";
        Require(Field<std::string>(battle, frame, "domain") == "naval"
            && Related(battle, "dillen.battle.field") == std::vector<Entity>{zone}
            && Field<Integer>(battle, state, "shot_count") == 0, "wrong naval encounter");
        for (Integer round = 1; round <= 3; ++round)
        {
            std::map<std::uint64_t, std::pair<double, double>> before;
            for (const auto* group : {&ships, &targets})
                for (const auto ship : *group)
                    before[ship.value] = {Field<double>(ship, military, "strength"), Field<double>(ship, military, "organisation")};
            AdvanceHour();
            const auto hour = Field<Integer>(battle, frame, "last_units");
            Require(hour == Field<Integer>(battle, frame, "started_units") + round
                && Field<Integer>(battle, frame, "recorded_units") == hour, "naval combat hour not settled");
            Integer shots = 0, hits = 0;
            double loss = 0.0;
            const auto inspect = [&](const std::vector<Entity>& side, const std::vector<Entity>& opposing) {
                for (const auto ship : side)
                {
                    Require(Field<Integer>(ship, combat, "last_settle_units") == hour
                        && Field<double>(ship, military, "pending_strength") == 0.0
                        && Field<double>(ship, military, "pending_organisation") == 0.0, "ship did not settle");
                    const auto& settled = Field<Value::Object>(ship, combat, "settlement");
                    const auto& previous = before.at(ship.value);
                    const auto damage = std::get<double>(settled.at("strength_loss").data);
                    const auto disorganisation = std::get<double>(settled.at("organisation_loss").data);
                    Require(settled.at("units") == Value(hour) && damage >= 0.0 && disorganisation >= 0.0
                        && std::abs(previous.first - Field<double>(ship, military, "strength") - damage) < 0.001
                        && std::abs(previous.second - Field<double>(ship, military, "organisation") - disorganisation) < 0.001,
                        "naval settlement did not reach ship " + std::to_string(ship.value));
                    loss += damage;
                    if (Field<Integer>(ship, combat, "last_fire_units") != hour) continue;
                    const auto& receipt = Field<Value::Object>(ship, combat, "receipt");
                    const auto targetsFiredAt = Related(ship, "dillen.force.fire_target");
                    Require(targetsFiredAt.size() == 1
                        && std::find(opposing.begin(), opposing.end(), targetsFiredAt.front()) != opposing.end()
                        && receipt.at("target_key") == Value(Field<std::string>(targetsFiredAt.front(), "dillen.force.node", "key"))
                        && Field<Integer>(ship, combat, "target_units") == hour
                        && receipt.at("units") == Value(hour) && receipt.at("engagement") == settled.at("engagement"),
                        "wrong naval fire target or hour");
                    shots += std::get<Integer>(receipt.at("shots").data);
                    hits += std::get<Integer>(receipt.at("hits").data);
                }
            };
            inspect(ships, targets);
            inspect(targets, ships);
            Require(hits >= 0 && hits <= shots && shots == Field<Integer>(battle, state, "shot_count")
                && hits == Field<Integer>(battle, state, "hit_count")
                && std::abs(loss - Field<double>(battle, state, "strength_loss")) < 0.001, "naval receipts disagree with battle");
            std::cout << "ASSEMBLY_SERVICE_NAVAL_FIRE battle=" << battle.value << " round=" << round
                << " shots=" << shots << " hits=" << hits << " strength_loss=" << loss << std::endl;
            if (shots > 0) return;
        }
        throw std::runtime_error("no naval shots after three combat hours");
    }

    void Contact(const std::map<std::string, Entity>& countries, Entity world) const
    {
        const auto flights = OpposingFlights(countries);
        const auto& patrol = flights.patrol;
        const auto& watch = flights.watch;
        const auto zone = flights.zone;
        std::cout << "ASSEMBLY_SERVICE_CONTACT_START patrol=" << patrol.unit.value << " watch=" << watch.unit.value
            << " from=" << Field<Integer>(patrol.station, geography, "source_id")
            << " intercept_from=" << Field<Integer>(watch.station, geography, "source_id")
            << " over=" << Field<Integer>(zone, geography, "source_id") << std::endl;
        PrepareContact(world, patrol, watch);
        const auto order = [&](const Flight& flight, const char* mode, const char* phase) {
            const auto program = std::string("dillen.force.missions::") + mode;
            const auto args = Arguments(flight.unit, {flight.country, zone});
            Predicate(program.c_str(), args, true);
            Apply(program.c_str(), args);
            Require(Field<bool>(flight.unit, mission, "enabled") && Field<std::string>(flight.unit, mission, "mode") == mode
                && Field<std::string>(flight.unit, mission, "phase") == phase
                && Field<kernel::MechanismReference>(flight.unit, mission, "issuer") == Reference(flight.country)
                && Field<kernel::MechanismReference>(flight.unit, mission, "outbound") == Reference(zone)
                && Related(flight.unit, "dillen.battle.member", true).empty(), program + " did not queue the mission");
        };
        Predicate("dillen.force.missions::air_superiority", Arguments(patrol.unit, {watch.country, zone}), false);
        order(watch, "air_intercept", "watch");
        order(patrol, "air_superiority", "patrol");
        const auto advance = [&] {
            AdvanceHour();
            for (const auto* flight : {&patrol, &watch})
                std::cout << "ASSEMBLY_SERVICE_CONTACT_STATE tick=" << engine.Query().Tick() << " wing=" << flight->wing.value
                    << " phase=" << Field<std::string>(flight->unit, mission, "phase")
                    << " reason=" << Field<std::string>(flight->unit, mission, "reason")
                    << " movement=" << Field<std::string>(flight->unit, movement, "status")
                    << " inputs=" << Field<Integer>(flight->wing, combat, "inputs_units")
                    << " fired=" << Field<Integer>(flight->wing, combat, "last_fire_units") << std::endl;
        };
        advance();
        Require(Related(patrol.unit, location) == std::vector<Entity>{zone}
            && Related(watch.unit, location) == std::vector<Entity>{watch.station}
            && Field<std::string>(watch.unit, mission, "phase") == "scrambled"
            && Field<std::string>(watch.unit, movement, "status") == "moving"
            && Related(patrol.unit, "dillen.battle.member", true).empty(), "patrol did not trigger a scramble");
        advance();
        const auto battles = Related(patrol.unit, "dillen.battle.member", true);
        Require(battles.size() == 1 && Related(watch.unit, "dillen.battle.member", true) == battles
            && Related(patrol.wing, "dillen.battle.member", true) == battles
            && Related(watch.wing, "dillen.battle.member", true) == battles, "missions did not engage in one battle");
        const auto battle = battles.front();
        const auto* air = "dillen.battle.sea_air";
        const auto* state = "dillen.battle.state";
        const auto started = Field<Integer>(battle, air, "started_units");
        Require(Field<std::string>(battle, air, "domain") == "air"
            && Related(battle, "dillen.battle.field") == std::vector<Entity>{zone}
            && Related(watch.unit, location) == std::vector<Entity>{zone}
            && Field<Integer>(battle, state, "hours") == 0 && Field<Integer>(battle, state, "shot_count") == 0,
            "wrong contact field or premature fire");
        const auto strength = [&](Entity wing) { return Field<double>(wing, military, "strength"); };
        const auto organisation = [&](Entity wing) { return Field<double>(wing, military, "organisation"); };
        const auto patrolStrength = strength(patrol.wing), watchStrength = strength(watch.wing);
        const auto patrolOrg = organisation(patrol.wing), watchOrg = organisation(watch.wing);
        advance();
        const auto hour = Field<Integer>(battle, air, "last_units");
        Require(hour == started + 1 && Field<Integer>(battle, air, "recorded_units") == hour
            && Field<Integer>(battle, state, "hours") == 1, "first air combat hour not recorded");
        Integer totalShots = 0, totalHits = 0;
        const auto checkFire = [&](Entity wing, Entity target, double oldStrength, double oldOrg) {
            const auto& receipt = Field<Value::Object>(wing, combat, "receipt");
            const auto& settled = Field<Value::Object>(wing, combat, "settlement");
            const auto shots = std::get<Integer>(receipt.at("shots").data);
            const auto hits = std::get<Integer>(receipt.at("hits").data);
            const auto lostStrength = std::get<double>(settled.at("strength_loss").data);
            const auto lostOrg = std::get<double>(settled.at("organisation_loss").data);
            totalShots += shots;
            totalHits += hits;
            Require(Related(wing, "dillen.force.fire_target") == std::vector<Entity>{target}
                && Field<Integer>(wing, combat, "inputs_units") == hour && Field<Integer>(wing, combat, "target_units") == hour
                && Field<Integer>(wing, combat, "last_fire_units") == hour && receipt.at("units") == Value(hour)
                && receipt.at("target_key") == Value(Field<std::string>(target, "dillen.force.node", "key"))
                && shots > 0 && hits >= 0 && hits <= shots, "invalid air fire receipt " + std::to_string(wing.value));
            Require(Field<Integer>(wing, combat, "last_settle_units") == hour && settled.at("units") == Value(hour)
                && settled.at("engagement") == receipt.at("engagement") && lostStrength >= 0.0 && lostOrg >= 0.0
                && std::abs(oldStrength - strength(wing) - lostStrength) < 0.001
                && std::abs(oldOrg - organisation(wing) - lostOrg) < 0.001
                && Field<double>(wing, military, "pending_strength") == 0.0
                && Field<double>(wing, military, "pending_organisation") == 0.0, "air settlement mismatch " + std::to_string(wing.value));
            std::cout << "ASSEMBLY_SERVICE_CONTACT battle=" << battle.value << " hour=" << hour << " wing=" << wing.value
                << " target=" << target.value << " shots=" << shots << " hits=" << hits
                << " strength_loss=" << lostStrength << " organisation_loss=" << lostOrg << std::endl;
        };
        checkFire(patrol.wing, watch.wing, patrolStrength, patrolOrg);
        checkFire(watch.wing, patrol.wing, watchStrength, watchOrg);
        Require(Field<Integer>(battle, state, "shot_count") == totalShots && Field<Integer>(battle, state, "hit_count") == totalHits
            && std::abs(Field<double>(battle, state, "strength_loss") - (patrolStrength - strength(patrol.wing))
                - (watchStrength - strength(watch.wing))) < 0.001
            && std::abs(Field<double>(battle, state, "organisation_loss") - (patrolOrg - organisation(patrol.wing))
                - (watchOrg - organisation(watch.wing))) < 0.001, "battle totals disagree with air receipts");
    }

    void NavalRebase(const std::map<std::string, Entity>& countries) const
    {
        const auto regionType = kernel::StableEntityTypeId("dillen.map.region");
        std::size_t ports = 0;
        for (const auto& [region, record] : engine.Query().Entities().All())
        {
            if (record.type != regionType || !Built(region, "naval_base")) continue;
            const auto outlets = Related(region, "dillen.map.port_sea");
            Require(outlets.size() == 1 && Field<Integer>(outlets.front(), geography, "is_sea") == 1,
                "naval base without a sea outlet at " + std::to_string(Field<Integer>(region, geography, "source_id")));
            ++ports;
        }
        const auto choice = Select(countries, true, Route::NavalRebase);
        const auto unit = choice.unit;
        const auto ships = Related(unit, "dillen.force.parent", true);
        const std::vector<Entity> origin{choice.origin};
        const std::vector<Entity> destination{choice.destination};
        const auto order = [&] { return Field<std::string>(unit, transport, "mission"); };
        const auto status = [&] { return Field<std::string>(unit, movement, "status"); };
        Apply("dillen.force.missions::naval_move", Arguments(unit, {choice.country, choice.destination}));
        Require(order() == "naval_move" && Related(unit, base) == origin, "explicit move must retain the old port");
        const auto group = Arguments(choice.country, {unit, choice.destination});
        Predicate("dillen.force.group::move", group, true);
        Apply("dillen.force.group::move", group);
        Require(order() == "naval_rebase" && status() == "moving"
            && Field<kernel::MechanismReference>(unit, transport, "destination") == Reference(choice.destination)
            && Related(unit, location) == origin && Related(unit, base) == origin,
            "friendly port order did not queue a rebase from the original station");
        {
            const auto& route = Field<Value::List>(unit, movement, "route");
            Require(route.size() == 2 && std::get<Value::Object>(route.back().data).at("province") == Value(Reference(choice.destination)),
                "rebase must sail via the outlet to the selected port");
            const auto& outlet = std::get<Value::Object>(route.front().data).at("province");
            const auto opensTo = [&](Entity port) {
                for (const auto sea : Related(port, "dillen.map.port_sea"))
                    if (outlet == Value(Reference(sea))) return true;
                return false;
            };
            Require(opensTo(choice.origin) && opensTo(choice.destination), "route did not use the ports' shared sea");
        }
        int hours = 0;
        const auto limit = static_cast<int>(std::ceil(choice.distance / choice.speed)) + 2;
        while (status() == "moving" && hours < limit)
        {
            AdvanceHour();
            ++hours;
            Require(Related(unit, base) == destination && order() == "naval_rebase", "wrong home port or premature order cleanup");
            for (const auto ship : ships) Require(Related(ship, base) == destination, "ship did not adopt the fleet base");
        }
        Require(status() == "arrived" && Related(unit, location) == destination
            && Field<Value::List>(unit, movement, "route").empty(), "fleet did not enter the selected port");
        for (const auto ship : ships) Require(Related(ship, location) == destination, "ship left behind on fleet arrival");
        AdvanceHour();
        Require(order() == "none" && Related(unit, base) == destination && Related(unit, location) == destination,
            "arrived rebase did not clear on the following hour");
        std::cout << "ASSEMBLY_SERVICE_NAVAL_REBASE from=" << Field<Integer>(choice.origin, geography, "source_id")
            << " to=" << Field<Integer>(choice.destination, geography, "source_id") << " hours=" << hours
            << " checked_ports=" << ports << std::endl;
    }

    void Run(const std::map<std::string, Entity>& countries, bool naval) const
    {
        const auto choice = Select(countries, naval);
        const auto unit = choice.unit;
        const auto parts = Related(unit, "dillen.force.parent", true);
        Require(!parts.empty(), "empty opening formation");
        const auto* name = naval ? "dillen.force.missions::naval_move" : "dillen.force.missions::air_rebase";
        const auto arguments = Arguments(unit, {choice.country, choice.destination});
        std::cout << "ASSEMBLY_SERVICE_MOVEMENT_START order=" << name << " unit=" << unit.value
            << " country=" << choice.country.value << " base_count=" << Related(unit, base).size()
            << " origin=" << Field<Integer>(choice.origin, geography, "source_id")
            << " destination=" << Field<Integer>(choice.destination, geography, "source_id")
            << " is_sea=" << Field<Integer>(choice.destination, geography, "is_sea")
            << " speed=" << choice.speed << " distance=" << choice.distance
            << " temporary_airfield=" << choice.temporaryAirfield << std::endl;
        Predicate(naval ? "dillen.force.movement::fleet_ready" : "dillen.force.movement::air_rebase_ready",
            Arguments(unit, {choice.country}), true);
        Predicate(naval ? "dillen.force.movement::naval_station" : "dillen.force.movement::air_station",
            Arguments(choice.origin, {choice.country}), true);
        if (naval) Predicate("dillen.force.missions::naval_rebase", arguments, false);
        if (choice.temporaryAirfield)
        {
            Predicate(name, arguments, false);
            PrepareAirfield(choice.destination);
        }
        if (!naval) Predicate("dillen.force.movement::air_rebase_site", Arguments(choice.destination, {choice.country}), true);
        Predicate(naval ? "dillen.force.movement::naval_leg" : "dillen.force.movement::air_leg",
            Arguments(choice.destination, {choice.country, choice.origin}), true);
        Predicate(name, arguments, true);
        Apply(name, arguments);
        const auto status = [&] { return Field<std::string>(unit, movement, "status"); };
        const auto route = [&]() -> const Value::List& { return Field<Value::List>(unit, movement, "route"); };
        Require(status() == "moving" && Field<Integer>(unit, movement, "steps") == 0
            && Field<double>(unit, movement, "progress") == 0.0
            && Field<kernel::MechanismReference>(unit, movement, "actor") == Reference(choice.country)
            && Field<kernel::MechanismReference>(unit, transport, "destination") == Reference(choice.destination)
            && Field<std::string>(unit, transport, "mission") == (naval ? "naval_move" : "air_rebase")
            && Related(unit, location) == std::vector<Entity>{choice.origin}
            && Related(unit, base) == std::vector<Entity>{choice.origin} && route().size() == 1,
            "order must queue exactly the selected leg without moving or rebasing immediately");
        const auto& leg = std::get<Value::Object>(route().front().data);
        const double length = std::get<double>(leg.at("length").data);
        const double speed = Field<double>(unit, movement, "speed");
        Require(leg.at("province") == Value(Reference(choice.destination))
            && std::abs(length - choice.distance) <= 0.011 && length > 0.0
            && std::abs(speed - choice.speed) <= 0.011 && speed > 0.0, "wrong route endpoint, distance or service speed");
        const auto hours = static_cast<int>(std::ceil(length / speed - 1e-8));
        Require(hours >= 1 && hours <= 4, "no short opening service route");
        const auto expectedBase = naval ? choice.origin : choice.destination;
        for (int hour = 1; hour <= hours; ++hour)
        {
            AdvanceHour();
            Require(Related(unit, base) == std::vector<Entity>{expectedBase}, "wrong base after movement hour");
            if (hour < hours)
                Require(status() == "moving" && Related(unit, location) == std::vector<Entity>{choice.origin}
                    && std::abs(Field<double>(unit, movement, "progress") - speed * hour) <= 0.011,
                    "incomplete leg did not accumulate movement");
        }
        Require(status() == "arrived" && route().empty() && Field<Integer>(unit, movement, "steps") == 1
            && Field<double>(unit, movement, "progress") == 0.0
            && Related(unit, location) == std::vector<Entity>{choice.destination}, "formation did not arrive");
        Require(Related(unit, "dillen.force.parent", true) == parts, "formation changed its members in transit");
        for (const auto member : parts)
        {
            Require(Related(member, location) == std::vector<Entity>{choice.destination}, "part did not move with formation");
            if (!naval) Require(Related(member, base) == std::vector<Entity>{choice.destination}, "wing did not rebase");
        }
        if (naval) Predicate(name, Arguments(unit, {choice.country, choice.origin}), true);
        std::cout << "ASSEMBLY_SERVICE_MOVEMENT_ARRIVED order=" << name << " hours=" << hours << std::endl;
    }
};

inline bool Check(host::StandaloneSession& session, const std::map<std::string, kernel::EntityId>& countries,
    std::uint64_t worldId, const kernel::AlgorithmExecutionPolicy& policy,
    const kernel::AlgorithmExecutionPolicy& commandPolicy, const std::vector<std::uint8_t>& opening)
{
    const Scenario scenario{session.Runtime(), policy, commandPolicy};
    const persistence::RuntimePersistenceService storage;
    bool complete = true;
    enum class Case { NavalMove, NavalRebase, AirRebase, AirContact, NavalContact };
    for (const auto scenarioCase : {Case::NavalMove, Case::NavalRebase, Case::AirRebase, Case::AirContact, Case::NavalContact})
    {
        bool passed = false;
        try
        {
            scenario.CheckClock(Entity{worldId});
            if (scenarioCase == Case::AirContact) scenario.Contact(countries, Entity{worldId});
            else if (scenarioCase == Case::NavalContact) scenario.NavalContact(countries, Entity{worldId});
            else if (scenarioCase == Case::NavalRebase) scenario.NavalRebase(countries);
            else scenario.Run(countries, scenarioCase == Case::NavalMove);
            passed = true;
        }
        catch (const std::exception& error)
        {
            std::cerr << "ASSEMBLY_SERVICE_MOVEMENT_FAILED " << error.what() << std::endl;
        }
        catch (...)
        {
            std::cerr << "ASSEMBLY_SERVICE_MOVEMENT_FAILED unexpected exception" << std::endl;
        }
        std::vector<std::uint8_t> restored;
        if (!storage.Load(session.Runtime(), opening) || !storage.Save(session.Runtime(), restored) || restored != opening)
        {
            std::cerr << "ASSEMBLY_SERVICE_MOVEMENT_RESTORE_FAILED" << std::endl;
            return false;
        }
        if (!passed) complete = false;
    }
    if (!complete) return false;
    std::cout << "ASSEMBLY_SERVICE_MOVEMENT naval_move=ok air_rebase=ok opening=restored air_contact=ok naval_fire=ok" << std::endl;
    return true;
}

}
