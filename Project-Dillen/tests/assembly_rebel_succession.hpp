#pragma once

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>
#include "kernel_runtime.hpp"

namespace dillen::tests::assembly_rebel_succession {

struct Scenario
{
    using Entity = kernel::EntityId;
    using Ref = kernel::MechanismReference;
    using Value = kernel::MechanismValue;
    using Outcome = kernel::AlgorithmSemanticPredicateOutcome;

    runtime::KernelRuntime& engine;
    const kernel::AlgorithmExecutionPolicy& policy;
    Entity world;

    static void Require(bool passed, const std::string& message)
    {
        if (!passed) throw std::runtime_error(message);
    }

    static Entity Named(const char* type, const char* name)
    {
        return kernel::StableEntityId(kernel::StableEntityDefinitionId(kernel::StableEntityTypeId(type), name));
    }

    Ref Reference(Entity subject) const
    {
        const auto* entity = engine.Query().Entities().Find(subject);
        Require(entity != nullptr, "missing entity " + std::to_string(subject.value));
        return {kernel::MechanismReferenceKind::Entity, entity->type.value, subject.value};
    }

    template<typename Type>
    Type Field(Entity subject, const char* component, const char* name) const
    {
        const auto type = kernel::StableComponentTypeId(component);
        const auto slot = engine.Catalog().ResolveComponentFieldSlot(type, 1, name);
        const auto* value = slot ? engine.Query().Components().FindField(subject, type, *slot) : nullptr;
        const auto* result = value ? std::get_if<Type>(&value->data) : nullptr;
        Require(result != nullptr, std::string(component) + "." + name + " missing on " + std::to_string(subject.value));
        return *result;
    }

    Entity Rebel(const char* tag) const
    {
        const auto type = kernel::StableEntityTypeId("dillen.rebel");
        for (const auto& [id, entity] : engine.Query().Entities().All())
            if (entity.type == type && Field<std::string>(id, "dillen.rebel.identity", "source_tag") == tag) return id;
        throw std::runtime_error(std::string("missing rebel actor ") + tag);
    }

    std::string Key(Ref reference) const
    {
        Require(reference.kind == kernel::MechanismReferenceKind::StaticDefinition, "expected a static definition");
        const kernel::StaticDefinitionId definition{reference.value};
        const auto& catalog = engine.Catalog();
        const auto slot = catalog.ResolveStaticDefinitionFieldSlot(definition, "source_key");
        const auto* value = slot ? catalog.FindStaticDefinitionValue(definition, *slot) : nullptr;
        Require(value != nullptr, "missing source_key");
        return std::get<std::string>(value->data);
    }

    std::vector<Entity> Links(Entity subject, const char* name, bool incoming = false) const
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

    runtime::SemanticEffectArguments Arguments(Entity subject, std::initializer_list<Entity> roles) const
    {
        runtime::SemanticEffectArguments args;
        args.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            Reference(subject).type, subject.value, {}};
        for (const auto member : roles) args.roles.emplace_back(std::vector<Ref>{Reference(member)});
        return args;
    }

    void Command(const char* name, Entity subject, std::initializer_list<Entity> roles, bool accept,
        Value::Object inputs = {}) const
    {
        auto args = Arguments(subject, roles);
        args.inputs = std::move(inputs);
        const auto revision = engine.Query().Revision();
        const auto result = engine.ApplyContextProgram(kernel::StableContextProgramId(name), std::nullopt,
            args, engine.Query().Tick(), policy);
        const bool passed = accept ? static_cast<bool>(result)
            : result.status == runtime::SemanticTransactionStatus::PreconditionRejected
                && result.precondition.outcome == Outcome::NoMatch && engine.Query().Revision() == revision;
        Require(passed, std::string(name) + (accept ? " expected success" : " expected clean denial")
            + " status=" + std::to_string(static_cast<int>(result.status))
            + " " + result.precondition.message + " " + result.effects.message);
    }

    void Peace(Entity former, Entity successor) const
    {
        const auto program = kernel::StableContextProgramId("dillen.diplomacy.war_actions::pair_facts");
        const auto result = engine.QueryContextPredicate(program, kernel::StableContextPredicateId(program, "at_war"),
            Arguments(former, {successor}), policy);
        Require(result.outcome == Outcome::NoMatch, "unexpected JAP-KOR war: " + result.message);
    }

    void Brigade(Entity part, Entity division, Entity supplier, const char* model) const
    {
        const auto values = Field<Value::Object>(part, "dillen.force.node", "values");
        Require(Links(part, "dillen.force.parent") == std::vector<Entity>{division}
            && Field<std::string>(part, "dillen.force.node", "kind") == "regiment"
            && Key(std::get<Ref>(values.at("type").data)) == model
            && std::get<Ref>(values.at("equipment_source").data) == Reference(supplier), "wrong brigade or supplier");
        const auto levels = Field<Value::Object>(supplier, "dillen.country.technology", "source_levels");
        const auto& components = std::get<Value::Object>(values.at("technology_components").data);
        Require(!components.empty(), "missing equipment technology rolls");
        for (const auto& [key, component] : components)
        {
            const auto upper = levels.count(key) ? std::get<std::int64_t>(levels.at(key).data) : 0;
            const auto level = std::get<std::int64_t>(component.data);
            Require(upper > 0 ? level >= 0 && level < upper : level == 0, "invalid rebel technology " + key);
        }
        const auto politics = Field<Value::Object>(supplier, "dillen.country.political_values", "values");
        const auto& modifiers = std::get<Value::Object>(politics.at("production_modifier_fields").data);
        const auto& efficiency = std::get<Value::Object>(modifiers.at("partisan_efficiency").data);
        const auto experience = std::get<double>(efficiency.at("total").data) - 1.0;
        Require(std::get<double>(values.at("experience").data) == (experience < 100.0 ? experience : 100.0),
            "experience did not come from the first target");
        const auto* military = "dillen.force.military";
        const auto subtotal = Field<Value::Object>(part, military, "paid_attributes");
        const auto effective = Field<Value::Object>(part, military, "paid_effective_attributes");
        const auto sources = Field<Value::Object>(part, military, "paid_effective_sources");
        const auto strength = std::get<double>(subtotal.at("max_strength").data);
        const auto organisation = std::get<double>(subtotal.at("default_organisation").data);
        Require(Field<bool>(part, military, "paid_attributes_ready") && Field<bool>(part, military, "paid_effective_ready")
            && Field<bool>(part, military, "initialized")
            && Field<std::string>(part, military, "paid_effective_status") == "ready_rebel_formation"
            && std::get<Ref>(sources.at("actor").data) == Reference(Rebel("REB"))
            && std::get<Ref>(sources.at("parent").data) == Reference(division)
            && std::get<Ref>(sources.at("equipment_source").data) == Reference(supplier)
            && std::get<double>(sources.at("officer_ratio").data) == 1.0
            && std::get<double>(effective.at("max_strength").data) == strength
            && std::get<double>(effective.at("max_organisation").data) == organisation
            && strength > 0.0 && organisation > 0.0
            && Field<double>(part, military, "strength") == (strength < 100.0 ? strength : 100.0)
            && Field<double>(part, military, "highest_strength") == Field<double>(part, military, "strength")
            && Field<double>(part, military, "organisation") == (organisation < 100.0 ? organisation : 100.0),
            "rebel brigade not initialized from paid stats and its actor's opening officer ratio");
    }

    void ScheduledLoss(Entity rebels, Entity site, Entity brigade, Entity faction) const
    {
        const auto advance = [&]() {
            const auto nextTick = engine.Query().Tick() + 1;
            const auto result = engine.RunTick(nextTick);
            Require(result && engine.Query().Tick() == nextTick, "rebel lifecycle world hour failed: " + std::to_string(nextTick));
        };
        const auto* military = "dillen.force.military";
        const auto origin = Field<std::int64_t>(world, "dillen.world.clock", "origin_units");
        const auto initial = Field<double>(brigade, military, "organisation");
        const auto strength = Field<double>(brigade, military, "strength");
        advance();
        const auto hourly = Field<Value::Object>(rebels, "dillen.rebel.runtime", "work");
        Require(std::get<std::int64_t>(hourly.at("hour_units").data) == origin + 1
            && std::get<double>(hourly.at("officers_needed").data) > 0.0
            && std::get<double>(hourly.at("officer_ratio").data) == 0.0
            && Field<double>(brigade, military, "organisation") == initial
            && Links(site, "dillen.rebel.faction_province", true).empty()
            && Links(faction, "dillen.rebel.faction_province").empty()
            && !Field<Value::Object>(faction, "dillen.rebel.faction", "sponsorship").count("held_since"),
            "hour one did not reconcile lost control before accounting REB officers");
        advance();
        Require(Field<double>(brigade, military, "organisation") == 0.0
            && Field<double>(brigade, military, "strength") == strength,
            "hour two failed to apply the previous officer ceiling without changing strength");
        for (int hour = 3; hour <= 24; ++hour) advance();
        const auto daily = Field<Value::Object>(rebels, "dillen.rebel.runtime", "work");
        const auto count = [&](const char* key) { return std::get<std::int64_t>(daily.at(key).data); };
        Require(count("hour_units") == origin + 24 && count("day_units") == origin + 24
            && count("eligible") > 0 && count("second_rolls") <= count("eligible")
            && count("passed_rolls") <= count("second_rolls")
            && count("passed_rolls") == count("risings") + count("blocked") + count("no_type")
            && !daily.count("month_units"), "1936.1.2 daily rolls missing or not accounted for");
        Command("dillen.rebels::hourly", world, {}, true);
        Command("dillen.rebels::daily", world, {}, true);
        Command("dillen.rebels::monthly", world, {}, true);
        Require(Field<Value::Object>(rebels, "dillen.rebel.runtime", "work") == daily,
            "duplicate hour/day or off-date monthly command consumed another phase");
        std::cout << "ASSEMBLY_REBEL scheduled hours=24 eligible=" << count("eligible")
            << " unresolved=" << count("unresolved") << " passed=" << count("passed_rolls")
            << " risings=" << count("risings") << " blocked=" << count("blocked") << '\n';
    }

    void Run(bool independent, bool checkLifecycle) const
    {
        const auto site = Named("dillen.map.region", "dillen.map.region_5455");
        const auto japan = Named("dillen.country", "dillen.country.jap");
        const auto korea = Named("dillen.country", "dillen.country.kor");
        const auto rebels = Rebel("REB");
        const auto* runtimeState = "dillen.rebel.runtime";
        const auto* factionState = "dillen.rebel.faction";
        const auto* rise = "dillen.rebels::rise_unopposed";
        const auto* loss = "dillen.rebels::lost_control";
        const auto* release = "dillen.rebels::scripted_independence";
        const auto* type = independent ? "nationalist_rebels" : "partisans";
        const auto* model = independent ? "militia_brigade" : "partisan_brigade";
        const auto government = Field<std::string>(japan, "dillen.country.government", "identifier");
        const auto before = Field<std::int64_t>(rebels, runtimeState, "generated_formations");
        const auto ready = Field<bool>(rebels, runtimeState, "actor_model_ready");
        Require(Links(site, "dillen.country.owns_region", true) == std::vector<Entity>{japan}
            && Links(site, "dillen.country.controls_region", true) == std::vector<Entity>{japan}
            && Links(site, "dillen.force.location", true).empty() && Links(korea, "dillen.country.owns_region").empty(),
            "expected the unoccupied 1936 JAP holding at Saishu");
        const Value::Object request{{"rebel_type", Value(type)}, {"brigades", Value(std::int64_t{independent ? 5 : 0})}};
        for (const auto* other : {"FLL", "RCM"}) Command(rise, site, {Rebel(other), world}, false, request);
        Command(rise, site, {rebels, world}, false,
            {{"rebel_type", Value("unknown_rebel_type")}, {"brigades", Value(std::int64_t{1})}});
        Command(rise, site, {rebels, world}, true, request);
        const Entity faction{Field<Ref>(rebels, runtimeState, "last_faction").value};
        const Entity army{Field<Ref>(rebels, runtimeState, "last_formation").value};
        const auto record = Field<Value::Object>(faction, factionState, "sponsorship");
        Require(Field<std::int64_t>(rebels, runtimeState, "generated_formations") == before + 1
            && Field<bool>(rebels, runtimeState, "actor_model_ready") == ready
            && Field<std::string>(rebels, runtimeState, "status") == "assembled_rebel_formation"
            && Field<bool>(faction, factionState, "initialized") && Key(Field<Ref>(faction, factionState, "type")) == type
            && Field<Ref>(faction, factionState, "original_owner") == Reference(japan)
            && Field<Ref>(faction, factionState, "equipment_source") == Reference(japan)
            && Field<Ref>(faction, factionState, "origin") == Reference(site)
            && !record.count("country") && std::get<std::string>(record.at("government").data) == government
            && std::get<Value::Object>(record.at("holdings").data).size() == 1
            && std::get<std::int64_t>(record.at("held_since").data) == Field<std::int64_t>(faction, factionState, "created_units")
            && (independent ? std::get<std::string>(record.at("independence").data) == "KOR" : !record.count("independence")),
            "invalid unsponsored faction or claimant");
        Require(Links(faction, "dillen.rebel.faction_actor") == std::vector<Entity>{rebels}
            && Links(faction, "dillen.rebel.faction_enemy") == std::vector<Entity>{japan}
            && Links(faction, "dillen.rebel.faction_province") == std::vector<Entity>{site}
            && Links(site, "dillen.rebel.controls_region", true) == std::vector<Entity>{rebels}
            && Links(site, "dillen.country.controls_region", true).empty()
            && Links(site, "dillen.country.owns_region", true) == std::vector<Entity>{japan}
            && Field<std::int64_t>(site, "dillen.map.underground", "partisan_pressure_milli") == 0,
            "occupation did not preserve ownership and switch exclusive control");
        const auto forces = Links(faction, "dillen.rebel.faction_force");
        Require(forces.size() == (independent ? 5u : 2u) && Field<std::string>(army, "dillen.force.node", "kind") == "division"
            && Links(army, "dillen.force.parent", true).size() + 1 == forces.size()
            && Links(army, "dillen.rebel.faction_force", true) == std::vector<Entity>{faction}, "wrong brigade clamp or army");
        for (const auto part : forces)
        {
            const auto values = Field<Value::Object>(part, "dillen.force.node", "values");
            Require(Links(part, "dillen.rebel.force_node", true) == std::vector<Entity>{rebels}
                && Links(part, "dillen.country.force_node", true).empty()
                && Links(part, "dillen.force.location") == std::vector<Entity>{site}
                && std::get<Ref>(values.at("rebel_faction").data) == Reference(faction), "incorrect REB force ownership");
            if (part != army) Brigade(part, army, japan, model);
        }
        Command(rise, site, {rebels, world}, false, request);
        Command(loss, site, {}, false);
        if (!independent)
        {
            Command(release, japan, {faction, korea, world}, false);
            const auto rota = Named("dillen.map.region", "dillen.map.region_10640");
            Require(Links(rota, "dillen.country.owns_region", true) == std::vector<Entity>{japan}
                && Links(rota, "dillen.country.controls_region", true) == std::vector<Entity>{japan}
                && Links(rota, "dillen.force.location", true).empty(), "expected empty Japanese Rota");
            Command(rise, rota, {rebels, world}, true, request);
            const Entity second{Field<Ref>(rebels, runtimeState, "last_formation").value};
            const auto secondParts = Links(second, "dillen.force.parent", true);
            const auto combined = Links(faction, "dillen.rebel.faction_force");
            const auto held = Field<Value::Object>(faction, factionState, "sponsorship");
            Require(second != army && secondParts.size() == 1 && combined.size() == forces.size() + 2
                && Field<Ref>(rebels, runtimeState, "last_faction") == Reference(faction)
                && Field<Ref>(faction, factionState, "origin") == Reference(site)
                && Field<std::int64_t>(rebels, runtimeState, "generated_formations") == before + 2
                && Links(rota, "dillen.rebel.faction_province", true) == std::vector<Entity>{faction}
                && Links(faction, "dillen.rebel.faction_enemy") == std::vector<Entity>{japan}
                && Links(faction, "dillen.rebel.faction_province").size() == 2
                && std::get<Value::Object>(held.at("holdings").data).size() == 2, "same-owner faction not reused");
            Brigade(secondParts.front(), second, japan, model);
            Command("dillen.military.actor.country.controller::assign", site, {japan}, true);
            Command(loss, site, {}, true);
            const auto remaining = Field<Value::Object>(faction, factionState, "sponsorship");
            Require(Links(site, "dillen.country.controls_region", true) == std::vector<Entity>{japan}
                && Links(site, "dillen.country.owns_region", true) == std::vector<Entity>{japan}
                && Links(site, "dillen.rebel.controls_region", true).empty()
                && Links(faction, "dillen.rebel.faction_province") == std::vector<Entity>{rota}
                && std::get<Value::Object>(remaining.at("holdings").data).size() == 1 && remaining.count("held_since")
                && Links(faction, "dillen.rebel.faction_force") == combined, "loss cleared more than one holding");
            Command(loss, site, {}, false);
            Command("dillen.military.actor.country.controller::assign", rota, {japan}, true);
            if (checkLifecycle) ScheduledLoss(rebels, rota, secondParts.front(), faction);
            else
            {
                Command(loss, rota, {}, true);
                const auto cleared = Field<Value::Object>(faction, factionState, "sponsorship");
                Require(!cleared.count("held_since") && std::get<Value::Object>(cleared.at("holdings").data).empty()
                    && Links(faction, "dillen.rebel.faction_province").empty(), "last holding was not cleared");
            }
            Command(loss, rota, {}, false);
            std::cout << "ASSEMBLY_REBEL REB partisans 5455+10640 reused=yes JAP-control-restored\n";
            return;
        }

        Peace(japan, korea);
        const auto china = Named("dillen.country", "dillen.country.chi");
        Command(release, china, {faction, korea, world}, false);
        Command(release, japan, {faction, china, world}, false);
        std::vector<std::pair<double, double>> beforeTransfer;
        const auto brigades = Links(army, "dillen.force.parent", true);
        for (const auto part : brigades)
            beforeTransfer.emplace_back(Field<double>(part, "dillen.force.military", "strength"),
                Field<double>(part, "dillen.force.military", "organisation"));
        Command("dillen.military.actor.country.force::attach", army, {korea}, false);
        Command(release, japan, {faction, korea, world}, true);
        Peace(japan, korea);
        Require(Field<bool>(korea, "dillen.country.lifecycle", "active")
            && Links(korea, "dillen.country.owns_region") == std::vector<Entity>{site}
            && Links(site, "dillen.country.owns_region", true) == std::vector<Entity>{korea}
            && Links(site, "dillen.country.controls_region", true) == std::vector<Entity>{korea}
            && Links(site, "dillen.rebel.controls_region", true).empty()
            && Field<std::string>(korea, "dillen.country.government", "identifier") == government,
            "KOR did not receive Saishu and the faction government");
        const auto finalRecord = Field<Value::Object>(faction, factionState, "sponsorship");
        Require(!Field<bool>(faction, factionState, "initialized") && std::get<bool>(finalRecord.at("wants_removal").data)
            && !finalRecord.count("held_since") && Links(faction, "dillen.rebel.faction_province").empty()
            && Links(faction, "dillen.rebel.faction_force").empty(), "faction not retired");
        for (const auto part : forces)
            Require(Links(part, "dillen.country.force_node", true) == std::vector<Entity>{korea}
                && Links(part, "dillen.rebel.force_node", true).empty()
                && Links(part, "dillen.force.location") == std::vector<Entity>{site}
                && (part == army || Links(part, "dillen.force.parent") == std::vector<Entity>{army})
                && !Field<Value::Object>(part, "dillen.force.node", "values").count("rebel_faction"),
                "handover changed or stranded a former rebel force");
        for (std::size_t index = 0; index < brigades.size(); ++index)
        {
            const auto part = brigades[index];
            Require(Field<double>(part, "dillen.force.military", "strength") == beforeTransfer[index].first
                && Field<double>(part, "dillen.force.military", "organisation") == beforeTransfer[index].second
                && !Field<bool>(part, "dillen.force.military", "paid_effective_ready")
                && Field<std::string>(part, "dillen.force.military", "paid_effective_status") == "owner_changed",
                "handover changed combat values or retained REB owner inputs");
        }
        Command(release, japan, {faction, korea, world}, false);
        std::cout << "ASSEMBLY_REBEL REB nationalist_rebels 5455 brigades=4 JAP->KOR scripted war=no\n";
    }
};

inline bool Check(const runtime::KernelRuntime& authority, std::uint64_t worldId,
    const kernel::AlgorithmExecutionPolicy& commandPolicy, bool checkLifecycle = false)
{
    try
    {
        for (const bool independent : {false, true})
        {
            auto copy = authority.Query().ForkWorld(authority.RngSnapshot(), authority.Query().Tick());
            runtime::KernelRuntime sandbox(copy, authority.Catalog(), runtime::WorldEventRetention::DispatchOnly);
            Scenario{sandbox, commandPolicy, kernel::EntityId{worldId}}.Run(independent, checkLifecycle);
        }
        return true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_REBEL failed: " << error.what() << '\n';
        return false;
    }
}

}
