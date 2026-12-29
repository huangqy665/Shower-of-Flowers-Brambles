#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>
#include "authoritative_world.hpp"
#include "kernel_runtime.hpp"
#include "runtime_persistence.hpp"

namespace dillen::tests::assembly_scripted_war_cases {

struct Scenario
{
    using Entity = kernel::EntityId;
    using Ref = kernel::MechanismReference;
    using Value = kernel::MechanismValue;
    using Save = std::vector<std::uint8_t>;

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

    static Entity Province(int number)
    {
        const auto key = "dillen.map.region_" + std::to_string(number);
        return Named("dillen.map.region", key.c_str());
    }

    const Entity republic = Named("dillen.country", "dillen.country.spr");
    const Entity nationalists = Named("dillen.country", "dillen.country.spa");

    void Apply(const char* name, Entity subject, std::initializer_list<Entity> roles) const
    {
        const auto result = engine.ApplyContextProgram(kernel::StableContextProgramId(name), std::nullopt,
            Arguments(subject, roles), engine.Query().Tick(), policy);
        Require(static_cast<bool>(result), std::string(name) + " status=" + std::to_string(static_cast<int>(result.status))
            + " " + result.precondition.message + " " + result.effects.message);
    }

    bool Flag(Entity country, const char* key) const
    {
        const auto flags = Field<Value::Object>(country, "dillen.script.flags", "flags");
        return flags.count(key) && flags.at(key) == Value(true);
    }

    bool Candidate(Entity country, const char* list, const char* event) const
    {
        const auto entries = Field<Value::List>(country, "dillen.country.ai", list);
        return std::find(entries.begin(), entries.end(), Value(event)) != entries.end();
    }

    std::optional<runtime::PendingContextCall> Pending(const char* name, Entity recipient, Entity source = {}) const
    {
        const auto program = kernel::StableContextProgramId(name);
        const auto* compiled = engine.Catalog().FindContextProgram(program);
        Require(compiled != nullptr, std::string("missing ") + name);
        std::optional<runtime::PendingContextCall> found;
        for (const auto& notice : engine.PendingContextCalls())
        {
            if (notice.program != program) continue;
            const auto& args = notice.arguments;
            Require(!found && notice.admitted && notice.dueTick == engine.Query().Tick()
                && args.subject && args.subject->kind == kernel::AlgorithmSemanticScopeSubjectKind::Entity
                && args.subject->type == Reference(recipient).type && args.subject->id == recipient.value,
                std::string(name) + " unexpected pending subject, duplicate or delay");
            const auto& roles = compiled->subject.roles;
            Require(roles.size() == args.roles.size(), std::string(name) + " role count changed");
            for (const auto* key : {"action_source", "action_recipient", "world"})
            {
                const auto role = std::find_if(roles.begin(), roles.end(),
                    [&](const auto& item) { return item.schema.name == key; });
                Require(role != roles.end(), std::string(name) + " missing role " + key);
                const auto expected = role->schema.name == "world" ? world
                    : role->schema.name == "action_source" ? source : recipient;
                const auto& values = args.roles[static_cast<std::size_t>(role - roles.begin())];
                Require(expected.value ? values && values->size() == 1 && values->front() == Reference(expected)
                    : !values || values->empty(), std::string(name) + " wrong " + key);
            }
            found = notice;
        }
        return found;
    }

    static Save Checkpoint(const runtime::KernelRuntime& source, const char* stage)
    {
        Save saved;
        const auto report = persistence::RuntimePersistenceService{}.Save(source, saved);
        Require(static_cast<bool>(report), std::string(stage) + " save status="
            + std::to_string(static_cast<int>(report.status)) + " " + report.message);
        return saved;
    }

    void Reload(const Save& saved, const char* stage) const
    {
        const auto report = persistence::RuntimePersistenceService{}.Load(engine, saved);
        Require(static_cast<bool>(report), std::string(stage) + " reload status="
            + std::to_string(static_cast<int>(report.status)) + " " + report.message);
    }

    void Choose(const char* name, Entity recipient, Entity source = {}) const
    {
        const auto before = Pending(name, recipient, source);
        Require(before.has_value(), std::string(name) + " not scheduled");
        Reload(Checkpoint(engine, name), name);
        const auto call = Pending(name, recipient, source);
        Require(call && call->sequence == before->sequence, std::string(name) + " pending sequence lost on reload");
        const auto result = engine.ApplyContextCall(call->sequence, kernel::StableContextEntryId(call->program, "$index:0"), policy);
        runtime::PendingContextCall leftover;
        Require(result && !engine.FindContextCall(call->sequence, leftover),
            std::string(name) + " status=" + std::to_string(static_cast<int>(result.status))
            + " " + result.precondition.message + " " + result.effects.message);
    }

    std::size_t Schedule() const
    {
        Apply("dillen.ai.session::initialize", world, {republic});
        Require(Field<Ref>(world, "dillen.ai.session", "player") == Reference(republic)
            && Candidate(republic, "event_pool", "2001") && Candidate(republic, "event_candidates", "2001")
            && !Candidate(nationalists, "event_pool", "2002")
            && !Pending("dillen.events::2001", republic) && !Pending("dillen.events::2002", nationalists, republic),
            "1936 SPR automatic candidate or triggered-only SPA successor mismatch");
        for (std::size_t sample = 1; sample <= 4096; ++sample)
        {
            Apply("dillen.events.policy::daily", world, {});
            if (Pending("dillen.events::2001", republic)) return sample;
        }
        throw std::runtime_error("real event policy never admitted 2001 in 4096 opening-state samples");
    }

    Entity War() const
    {
        const auto declared = Links(republic, "dillen.war.attacker", true);
        Require(declared.size() == 1 && Links(nationalists, "dillen.war.defender", true) == declared,
            "2001 did not declare exactly one SPR to SPA war");
        const auto conflict = declared.front();
        Require(Links(conflict, "dillen.war.attacker") == std::vector<Entity>{republic}
            && Links(conflict, "dillen.war.defender") == std::vector<Entity>{nationalists},
            "1936 declaration enlisted unrelated countries");
        const auto terms = Field<Value::Object>(conflict, "dillen.war.state", "values");
        Require(terms.at("declared_by") == Value(Reference(republic)) && terms.at("declared_on") == Value(Reference(nationalists))
            && terms.at("limited") == Value(false) && terms.at("opening_goal") == Value("civil_war")
            && terms.at("action_units") == terms.at("start_units"), "wrong declaration state");
        const auto& goals = std::get<Value::List>(terms.at("added_goals").data);
        Require(goals.size() == 2, "civil war must retain both goals");
        for (const auto country : {republic, nationalists})
        {
            const auto opponent = country == republic ? nationalists : republic;
            Require(std::count_if(goals.begin(), goals.end(), [&](const auto& item) {
                const auto& goal = std::get<Value::Object>(item.data);
                return goal.at("casus_belli") == Value("civil_war") && goal.at("actor") == Value(Reference(country))
                    && goal.at("receiver") == Value(Reference(opponent));
            }) == 1, "wrong actor or recipient in civil war goals");
            const auto cooldown = Field<Value::Object>(country, "dillen.diplomacy.war_goal_clock", "next_against");
            Require(cooldown.count(Field<std::string>(opponent, "dillen.country.identity", "source_tag")),
                "civil war goal did not set the bilateral cooldown");
        }
        return conflict;
    }

    double Manpower(Entity country) const
    {
        const auto stock = Field<Value::Object>(country, "dillen.country.stockpiles", "amounts");
        return std::get<double>(stock.at("manpower").data);
    }

    std::set<Entity> Forces() const
    {
        std::set<Entity> result;
        for (const auto owner : {republic, nationalists})
        {
            const auto units = Links(owner, "dillen.country.force_node");
            result.insert(units.begin(), units.end());
        }
        return result;
    }

    void Brigades(const std::set<Entity>& before, const std::map<int, std::size_t>& expected) const
    {
        std::map<int, std::size_t> actual;
        for (const auto unit : Forces())
        {
            if (before.count(unit) || Field<std::string>(unit, "dillen.force.node", "kind") != "regiment") continue;
            const auto sites = Links(unit, "dillen.force.location");
            const auto parents = Links(unit, "dillen.force.parent");
            const auto owners = Links(unit, "dillen.country.force_node", true);
            Require(sites.size() == 1 && parents.size() == 1 && owners.size() == 1
                && Links(sites.front(), "dillen.country.controls_region", true) == owners
                && Links(parents.front(), "dillen.country.force_node", true) == owners
                && Links(parents.front(), "dillen.force.location") == sites, "current did not resolve to the local controller");
            const auto province = Field<std::int64_t>(sites.front(), "dillen.map.geography", "source_id");
            ++actual[static_cast<int>(province)];
            const auto parts = Links(parents.front(), "dillen.force.parent", true);
            Require(std::count_if(parts.begin(), parts.end(), [&](Entity part) {
                return Field<std::string>(part, "dillen.force.node", "kind") == "regiment";
            }) <= 4, "scripted brigade overfilled a formation");
            const auto values = Field<Value::Object>(unit, "dillen.force.node", "values");
            const auto& levels = std::get<Value::Object>(values.at("technology_components").data);
            Require(Field<std::string>(unit, "dillen.force.node", "key") == "infantry_brigade"
                && std::all_of(levels.begin(), levels.end(), [](const auto& entry) {
                    return std::get<std::int64_t>(entry.second.data) == 0;
                }), "scripted infantry did not use the unupgraded equipment type");
            const auto* military = "dillen.force.military";
            Require(Field<bool>(unit, military, "initialized") && Field<bool>(unit, military, "paid_effective_ready"),
                "event brigade lacks actual formation attributes");
            const auto effective = Field<Value::Object>(unit, military, "paid_effective_attributes");
            const auto ceiling = std::get<std::int64_t>(effective.at("max_organisation_raw").data);
            const auto strength = std::get<double>(effective.at("max_strength").data);
            Require(Field<double>(unit, military, "organisation") == static_cast<double>(std::max<std::int64_t>(0, ceiling / 2)) / 1000.0
                && Field<double>(unit, military, "strength") == std::floor(strength * 1000.0 / 2.0) / 1000.0
                && Field<double>(unit, military, "highest_strength") == Field<double>(unit, military, "strength"),
                "event brigade did not receive half of its effective ceilings");
        }
        Require(actual == expected, "wrong province or number of event infantry brigades");
    }

    void Garrison() const
    {
        const auto madrid = Province(4540);
        const auto units = Links(madrid, "dillen.force.location", true);
        const auto formation = std::find_if(units.begin(), units.end(), [&](Entity unit) {
            return Field<std::string>(unit, "dillen.force.node", "kind") == "division"
                && Links(unit, "dillen.country.force_node", true) == std::vector<Entity>{republic};
        });
        Require(formation != units.end(), "no real Republican division at Madrid");
        Apply("dillen.military.actor.country.controller::assign", madrid, {nationalists});
        Require(Links(madrid, "dillen.country.controls_region", true) == std::vector<Entity>{nationalists},
            "controlled hostile occupation of Madrid did not take effect");
        Apply("dillen.force.scripted_war::contact", *formation, {republic, world});
        Require(Links(madrid, "dillen.country.controls_region", true) == std::vector<Entity>{republic},
            "stationary Republican division did not recover an unopposed Madrid");
    }

    void Defection() const
    {
        const auto before = Manpower(nationalists);
        const auto receiving = Manpower(republic);
        const auto originals = Links(nationalists, "dillen.country.force_node");
        const auto program = kernel::StableContextProgramId("dillen.events::2005");
        const auto* definition = engine.Catalog().FindContextProgram(program);
        Require(definition != nullptr, "missing separate Spanish defection event");
        auto args = Arguments(nationalists, {});
        for (const auto& role : definition->subject.roles)
        {
            std::vector<Ref> members;
            if (role.schema.name == "world") members.push_back(Reference(world));
            if (role.schema.name == "action_recipient") members.push_back(Reference(nationalists));
            args.roles.emplace_back(std::move(members));
        }
        const auto result = engine.ApplyContextProgram(program, kernel::StableContextEntryId(program, "$index:0"),
            args, engine.Query().Tick(), policy);
        Require(static_cast<bool>(result), "controlled 2005: " + result.precondition.message + " " + result.effects.message);
        const auto amount = Field<double>(republic, "dillen.country.split", "transferred_manpower");
        Require(std::abs(Manpower(nationalists) - before + amount) < 0.000001
            && std::abs(Manpower(republic) - receiving - amount) < 0.000001
            && std::abs(amount - before * 0.45) < 0.001001, "2005 failed to transfer the actual manpower share");
        std::int64_t moved = 0;
        for (const auto unit : originals)
        {
            const auto kind = Field<std::string>(unit, "dillen.force.node", "kind");
            if (kind == "regiment" || kind == "ship" || kind == "wing"
                || Links(unit, "dillen.country.force_node", true) != std::vector<Entity>{republic}) continue;
            ++moved;
            const auto site = Links(unit, "dillen.force.location");
            Require(site.size() == 1 && Field<Ref>(unit, "dillen.force.movement", "actor") == Reference(republic)
                && !Field<Value::Object>(unit, "dillen.force.node", "values").count("split_return_site"),
                "defected formation still carries donor orders or an undelivered return");
            for (const auto part : Links(unit, "dillen.force.parent", true))
                Require(Links(part, "dillen.country.force_node", true) == std::vector<Entity>{republic}
                    && Links(part, "dillen.force.location") == site, "defection detached a brigade from its division");
        }
        Require(moved > 0, "controlled 2005 did not exercise a formation transfer");
        Require(moved == Field<std::int64_t>(republic, "dillen.country.split", "transferred_formations"),
            "2005 transfer ledger disagrees with actual formations");
        std::cout << "ASSEMBLY_SCRIPTED_WAR controlled_defection=2005 moved=" << moved << std::endl;
    }

    void Settle(Entity conflict) const
    {
        const auto* readings = "dillen.country.daily";
        const auto type = kernel::StableComponentTypeId(readings);
        kernel::WorldTransaction setup;
        const auto set = [&](const char* field, Value value) {
            const auto slot = engine.Catalog().ResolveComponentFieldSlot(type, 1, field);
            Require(static_cast<bool>(slot), std::string("missing ") + field);
            setup.commands.push_back(kernel::WorldCommand::SetComponentField(nationalists, type, *slot, std::move(value)));
        };
        set("surrender_known", Value(true));
        set("surrender_progress", Value(100.0));
        Require(static_cast<bool>(engine.ApplyImmediate(setup, engine.Query().Tick())), "surrender reading rejected");
        Apply("dillen.diplomacy.surrender::daily", world, {});
        Reload(Checkpoint(engine, "settled"), "settled");
        const auto journal = Field<Value::Object>(nationalists, readings, "surrender_case");
        Require(journal.at("war") == Value(Reference(conflict))
            && journal.at("victor") == Value(Reference(republic)) && journal.at("civil_war_claimant") == Value(Reference(republic))
            && journal.at("requires_script") == Value(false) && journal.count("civil_war_roll")
            && std::get<std::int64_t>(journal.at("civil_war_hosts").data) == 0, "civil settlement lost the event war or claimant");
        Require(!Field<bool>(nationalists, "dillen.country.lifecycle", "active")
            && Links(nationalists, "dillen.country.owns_region").empty()
            && Links(nationalists, "dillen.country.force_node").empty()
            && Links(nationalists, "dillen.war.defender", true).empty()
            && Links(Province(4155), "dillen.country.owns_region", true) == std::vector<Entity>{republic}
            && Links(Province(4155), "dillen.country.controls_region", true) == std::vector<Entity>{republic},
            "scripted civil war did not settle Burgos and the defeated formations");
    }

    void Run() const
    {
        const auto samples = Schedule();
        const auto initial = Forces();
        const auto manpower = Manpower(republic);
        Require(!Flag(republic, "spanish_civil_war") && Links(nationalists, "dillen.country.owns_region").empty(),
            "civil war already in progress before 2001");
        Choose("dillen.events::2001", republic);
        const auto conflict = War();
        Require(Flag(republic, "spanish_civil_war") && Flag(nationalists, "spanish_civil_war")
            && Field<bool>(nationalists, "dillen.country.lifecycle", "active")
            && Links(nationalists, "dillen.country.owns_region").size() == 113
            && Links(nationalists, "dillen.country.capital_region") == std::vector<Entity>{Province(4155)}
            && std::abs(Field<double>(nationalists, "dillen.country.split", "transferred_manpower") - manpower * 0.55) < 0.001001,
            "2001 failed to establish SPA, Burgos, the 113 titles or the 55 percent manpower transfer");
        Brigades(initial, {{4540, 2}});
        const auto firstWave = Forces();
        Choose("dillen.events::2002", nationalists, republic);
        Brigades(firstWave, {{4155, 4}, {4353, 7}, {4593, 2}, {5125, 2}, {10729, 1}, {5319, 1}, {4913, 1}});
        Require(Flag(nationalists, "new_units") && War() == conflict, "2002 did not finish in the original civil war");
        Apply("dillen.events.policy::monthly", world, {});
        Require(!Candidate(republic, "event_candidates", "2001"), "2001 stayed eligible during the civil war");
        const auto active = Checkpoint(engine, "active civil war");
        Garrison();
        Reload(active, "before 2005");
        Defection();
        Reload(active, "before settlement");
        Settle(conflict);
        std::cout << "ASSEMBLY_SCRIPTED_WAR opening_policy_samples=" << samples
            << " 2001->2002 titles=113 brigades=2+18 garrison=ok controlled_settlement=ok reload=ok" << std::endl;
    }
};

inline bool Check(const runtime::KernelRuntime& authority, std::uint64_t worldId,
    const kernel::AlgorithmExecutionPolicy& commandPolicy)
{
    try
    {
        world::AuthoritativeWorld branch;
        runtime::KernelRuntime sandbox(branch, authority.Catalog(), runtime::WorldEventRetention::DispatchOnly);
        const Scenario scenario{sandbox, commandPolicy, kernel::EntityId{worldId}};
        scenario.Reload(Scenario::Checkpoint(authority, "opening"), "opening");
        scenario.Run();
        return true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "assembly scripted war: " << error.what() << std::endl;
        return false;
    }
}

}
