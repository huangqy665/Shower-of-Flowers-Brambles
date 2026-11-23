#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <iostream>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "../native_world_inspector.hpp"
#include "../native_world_session.hpp"
#include "runtime_persistence.hpp"

namespace dillen::apps {

using RoundNineProductionCompiler = std::function<kernel::AlgorithmSemanticContextTransaction(
    const std::string&, const std::string&, const std::string&)>;

namespace round9_production_detail {

using Value = kernel::MechanismValue;
using Entity = kernel::EntityId;
using Bytes = std::vector<std::uint8_t>;

inline void Require(bool accepted, const std::string& message)
{
    if (!accepted) throw std::runtime_error("round9 production acceptance: " + message);
}

inline const Value& Member(const Value& value, const std::string& name)
{
    const auto* member = NativeWorldInspector::Member(&value, name);
    Require(member != nullptr, "missing explicit input/result: " + name);
    return *member;
}

inline std::int64_t Integer(const Value& value) { return std::get<std::int64_t>(value.data); }
inline double Decimal(const Value& value) { return std::get<double>(value.data); }
inline Entity Identity(const Value& value)
{
    const auto& reference = std::get<kernel::MechanismReference>(value.data);
    Require(reference.kind == kernel::MechanismReferenceKind::Entity, "expected an entity identity");
    return Entity{reference.value};
}

class Fixture
{
public:
    Fixture(host::StandaloneSession& source, const RoundNineProductionCompiler& compiler,
        const kernel::AlgorithmExecutionPolicy& policy)
        : session(source), world(source.World()), runtime(world, source.Catalog()), compile(compiler), policy(policy)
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
    const Value& Field(Entity entity, const std::string& component, const std::string& name) const
    {
        const auto type = kernel::StableComponentTypeId(component);
        const auto slot = session.Catalog().ResolveComponentFieldSlot(type, 1, name);
        const auto* record = world.Components().Find(entity, type);
        Require(record && slot, "missing authoritative field " + component + "." + name);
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
        for (const auto id : edges)
        {
            const auto* edge = world.Relations().Find(id);
            Require(edge != nullptr, "dangling relation index");
            result.push_back(incoming ? edge->source : edge->target);
        }
        std::sort(result.begin(), result.end());
        return result;
    }
    runtime::SemanticTransactionResult Execute(const std::string& effect, Entity subject,
        const std::string& type, const std::string& library, Entity actor)
    {
        const auto key = std::make_tuple(effect, type, library);
        auto found = programs.find(key);
        if (found == programs.end()) found = programs.emplace(key, compile(effect, type, library)).first;
        const auto& program = found->second;
        runtime::SemanticEffectArguments arguments;
        arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            kernel::StableEntityTypeId(type).value, subject.value, {}};
        for (const auto& role : program.effects.subject.roles)
        {
            if (role.schema.name == "world") arguments.roles.push_back(std::vector<kernel::MechanismReference>{
                {kernel::MechanismReferenceKind::Entity, kernel::StableEntityTypeId("dillen.world.state").value,
                    NativeWorldClockBinding().entity.value}});
            else if (role.schema.name == "actor") arguments.roles.push_back(std::vector<kernel::MechanismReference>{
                {kernel::MechanismReferenceKind::Entity, kernel::StableEntityTypeId("dillen.country").value, actor.value}});
            else arguments.roles.push_back(std::nullopt);
        }
        return runtime.ApplySemanticTransaction(program, arguments, world.Tick(), policy);
    }
    void Commit(const std::string& effect, Entity subject, const std::string& type,
        const std::string& library, Entity actor, std::ostream& output)
    {
        const auto before = Save();
        const auto result = Execute(effect, subject, type, library, actor);
        if (!result) Require(Save() == before, "rejected transaction leaked state: " + effect);
        output << "ROUND9 PRODUCTION COMMAND: " << effect << " instructions="
            << result.budget.instructionsConsumed << " budget=" << policy.instructionBudget << '\n' << std::flush;
        Require(static_cast<bool>(result), effect + " rejected: " + result.effects.message);
    }
    void AdvanceDay()
    {
        const auto clock = NativeWorldClockBinding();
        const auto& reference = std::get<kernel::MechanismReference>(Field(clock.entity,
            "dillen.world.clock", "calendar").data);
        const auto* definition = session.StaticDefinitions().Find(kernel::StaticDefinitionId{reference.value});
        Require(definition != nullptr, "missing calendar definition");
        const auto day = Integer(definition->fields.at(clock.unitsPerDayField));
        const auto tick = Integer(definition->fields.at(clock.unitsPerTickField));
        Require(day > 0 && tick > 0 && day % tick == 0, "calendar does not have whole ticks per day");
        for (std::int64_t index = 0; index < day / tick; ++index)
        {
            std::uint64_t completed = 0;
            std::string message;
            Require(host::AdvanceWorldClock(runtime, clock, 1, completed, message) && completed == 1,
                "actual clock/daily progression failed: " + message);
            for (const auto& invocation : runtime.LastTickAlgorithms().invocations)
                Require(static_cast<bool>(invocation), "scheduled algorithm rejected: " + invocation.message);
        }
    }
    Value Project(Entity actor, const char* field, std::int64_t id, bool required = true) const
    {
        const Value* selected = nullptr;
        for (const auto& item : std::get<Value::List>(Field(actor, "dillen.country.projects", field).data))
            if (Integer(Member(item, "id")) == id)
            {
                Require(selected == nullptr, "duplicate project identity");
                selected = &item;
            }
        if (required) Require(selected != nullptr, "missing project " + std::to_string(id));
        return selected ? *selected : Value(Value::Object{});
    }
    Value Completion(Entity actor, std::int64_t project) const
    {
        const Value* selected = nullptr;
        for (const auto& item : std::get<Value::List>(Field(actor, "dillen.country.projects", "completed").data))
        {
            const auto* origin = NativeWorldInspector::Member(&item, "project_id");
            if (origin && Integer(*origin) == project)
            {
                Require(selected == nullptr, "multiple completions for one-piece refit");
                selected = &item;
            }
        }
        return selected ? *selected : Value(Value::Object{});
    }

    host::StandaloneSession& session;
    world::AuthoritativeWorld world;
    runtime::KernelRuntime runtime;
    persistence::RuntimePersistenceService persistence;
    const RoundNineProductionCompiler& compile;
    kernel::AlgorithmExecutionPolicy policy;
    std::map<std::tuple<std::string, std::string, std::string>, kernel::AlgorithmSemanticContextTransaction> programs;
};

}

inline void CheckRoundNineModernizationAcceptance(host::StandaloneSession& session,
    const RoundNineProductionCompiler& compile, const kernel::AlgorithmExecutionPolicy& policy,
    std::ostream& output = std::cout)
{
    using namespace round9_production_detail;
    Require(session.IsReady(), "requires a ready real-world session");
    Fixture fixture(session, compile, policy);
    const auto live = fixture.Save(session.Runtime());
    try
    {
        NativeWorldInspector inspector(session);
        const auto actor = inspector.Country("CHI");
        Require(static_cast<bool>(actor), "CHI is not registered");
        fixture.Commit("production_share = 0.5", actor, "dillen.country", "game.production", actor, output);
        fixture.AdvanceDay();
        const auto levels = std::get<Value::Object>(fixture.Field(actor, "dillen.country.projects", "levels").data);
        Entity selected;
        std::string component;
        std::int64_t initialLevel = 0;
        for (const auto force : fixture.Related(actor, "dillen.country.force_node"))
        {
            if (fixture.Field(force, "dillen.force.node", "kind") != Value("regiment")
                || fixture.Field(force, "dillen.force.military", "initialized") != Value(true)
                || fixture.Related(force, "dillen.country.force_node", true) != std::vector<Entity>{actor}
                || !fixture.Related(force, "dillen.rebel.force_node", true).empty()) continue;
            if (!NativeWorldInspector::Member(&fixture.Field(force, "dillen.force.node", "values"), "is_reserve")) continue;
            fixture.Commit("refresh_unit_technology_attributes = yes", force, "dillen.force.node",
                "game.technology.unit_attributes", actor, output);
            const auto& values = fixture.Field(force, "dillen.force.node", "values");
            const auto* paid = NativeWorldInspector::Member(&values, "technology_components");
            if (!paid) continue;
            for (const auto& entry : std::get<Value::Object>(paid->data))
            {
                const auto known = levels.find(entry.first);
                const auto* installed = std::get_if<std::int64_t>(&entry.second.data);
                const auto* available = known == levels.end() ? nullptr : std::get_if<std::int64_t>(&known->second.data);
                if (installed && available && *installed >= 0 && *available > *installed)
                {
                    selected = force;
                    component = entry.first;
                    initialLevel = *installed;
                    break;
                }
            }
            if (selected) break;
        }
        Require(static_cast<bool>(selected),
            "no real installed component below current CHI technology; an upgrade fixture was not invented");
        fixture.Commit("set_upgrading = yes", selected, "dillen.force.node", "game.military.modernization", actor, output);
        const auto advance = "advance_upgrade_component = " + component;
        const auto installedLevel = [&]() {
            return Integer(Member(Member(fixture.Field(selected, "dillen.force.node", "values"), "technology_components"), component));
        };
        bool spent = false;
        unsigned days = 0;
        for (; days < 120 && installedLevel() == initialLevel; ++days)
        {
            Require(Decimal(fixture.Field(actor, "dillen.country.projects", "production_left")) >= 1.0,
                "less than one actual unspent IC; upgrade budget is not fabricated");
            const auto strength = fixture.Field(selected, "dillen.force.military", "strength");
            const auto organisation = fixture.Field(selected, "dillen.force.military", "organisation");
            const auto provenance = fixture.Field(selected, "dillen.source.initialization", "history");
            const auto beforeStep = fixture.Save();
            const auto execute = [&]() {
                fixture.Commit("reserve_upgrade_budget = 1.0", actor, "dillen.country", "game.military.modernization", actor, output);
                fixture.Commit(advance, selected, "dillen.force.node", "game.military.modernization", actor, output);
                fixture.Commit("release_upgrade_budget = yes", actor, "dillen.country", "game.military.modernization", actor, output);
            };
            execute();
            Require(fixture.Field(selected, "dillen.force.military", "strength") == strength
                && fixture.Field(selected, "dillen.force.military", "organisation") == organisation
                && fixture.Field(selected, "dillen.source.initialization", "history") == provenance,
                "paid upgrade healed the force or changed historical provenance");
            const auto allocated = Integer(fixture.Field(actor, "dillen.country.modernization", "allocated_raw"));
            const auto paid = Integer(fixture.Field(actor, "dillen.country.modernization", "spent_raw"));
            const auto returned = Integer(fixture.Field(actor, "dillen.country.modernization", "returned_raw"));
            Require(allocated == paid + returned && paid >= 0 && returned >= 0
                && fixture.Field(actor, "dillen.country.modernization", "budget_open") == Value(false),
                "upgrade budget was not conserved and closed");
            spent = spent || paid > 0;
            const auto afterStep = fixture.Save();
            if (days == 0)
            {
                fixture.Load(beforeStep);
                execute();
                Require(fixture.Save() == afterStep, "upgrade reserve/advance/release replay diverged");
            }
            fixture.Load(afterStep);
            Require(fixture.Save() == afterStep, "upgrade save/reload diverged");
            if (installedLevel() == initialLevel) fixture.AdvanceDay();
        }
        Require(installedLevel() == initialLevel + 1,
            "paid component did not install exactly one level within 120 real days");
        output << "ROUND9 MODERNIZATION ACCEPTANCE PASS: " << component << ' ' << initialLevel
            << " -> " << installedLevel() << "; actual available IC, budget conservation, no healing, deterministic reload; "
            << "observed_positive_charge=" << spent << ". Not national automatic allocation or all components.\n" << std::flush;
    }
    catch (...)
    {
        Require(fixture.Save(session.Runtime()) == live, "isolated upgrade failure mutated the live session");
        throw;
    }
    Require(fixture.Save(session.Runtime()) == live, "isolated upgrade acceptance mutated the live session");
}

inline void CheckRoundNineProductionAcceptance(host::StandaloneSession& session,
    const RoundNineProductionCompiler& compile, const kernel::AlgorithmExecutionPolicy& policy,
    std::ostream& output = std::cout)
{
    using namespace round9_production_detail;
    Require(session.IsReady(), "requires a ready real-world session");
    Fixture fixture(session, compile, policy);
    const auto live = fixture.Save(session.Runtime());
    try
    {
        NativeWorldInspector inspector(session);
        const auto actor = inspector.Country("CHI");
        Require(static_cast<bool>(actor), "CHI is not registered");
        Require(std::get<Value::List>(fixture.Field(actor, "dillen.country.projects", "production").data).empty(),
            "acceptance requires an empty CHI queue; existing projects are not discarded");
        fixture.AdvanceDay();
        output << "ROUND9 PRODUCTION INPUT: CHI manpower="
            << Decimal(Member(fixture.Field(actor, "dillen.country.stockpiles", "amounts"), "manpower"))
            << " available_ic=" << Decimal(fixture.Field(actor, "dillen.country.daily", "available_ic")) << '\n';
        Entity source;
        Entity parent;
        Entity site;
        std::string targetKey;
        const kernel::StaticDefinition* refitGraph = nullptr;
        std::map<std::string, const kernel::StaticDefinition*> unitDefinitions;
        for (const auto& definition : session.StaticDefinitions().All())
        {
            if (definition.type == kernel::StableStaticDefinitionTypeId("dillen.unit.refit_graph"))
            {
                Require(refitGraph == nullptr, "ambiguous frozen refit graph");
                refitGraph = &definition;
            }
            if (definition.type == kernel::StableStaticDefinitionTypeId("dillen.unit.definition"))
                Require(unitDefinitions.emplace(std::get<std::string>(definition.fields.at("source_key").data),
                    &definition).second, "ambiguous frozen unit source key");
        }
        Require(refitGraph != nullptr, "missing frozen refit graph; upgrade paths are not invented");
        std::map<std::string, std::vector<std::string>> allowedTargets;
        const auto& activeUnits = fixture.Field(actor, "dillen.country.technology", "active_units");
        for (const auto& edge : std::get<Value::List>(refitGraph->fields.at("edges").data))
        {
            const auto& base = std::get<std::string>(Member(edge, "base").data);
            const auto& target = std::get<std::string>(Member(edge, "target").data);
            const auto targetDefinition = unitDefinitions.find(target);
            if (base == target || targetDefinition == unitDefinitions.end()) continue;
            const auto& fields = targetDefinition->second->fields;
            if (fields.at("type") != Value("land")) continue;
            const auto active = fields.find("active");
            const auto* technologyActive = NativeWorldInspector::Member(&activeUnits, target);
            if ((active != fields.end() && active->second == Value(true))
                || (technologyActive && *technologyActive == Value(true)))
                allowedTargets[base].push_back(target);
        }
        for (const auto node : fixture.Related(actor, "dillen.country.force_node"))
        {
            if (fixture.Field(node, "dillen.force.node", "kind") != Value("regiment")) continue;
            const auto& values = fixture.Field(node, "dillen.force.node", "values");
            const auto* type = NativeWorldInspector::Member(&values, "type");
            if (!type) continue;
            const auto& reference = std::get<kernel::MechanismReference>(type->data);
            const auto* definition = session.StaticDefinitions().Resolve(reference);
            if (!definition || definition->type != kernel::StableStaticDefinitionTypeId("dillen.unit.definition")) continue;
            const auto targets = allowedTargets.find(std::get<std::string>(definition->fields.at("source_key").data));
            if (targets == allowedTargets.end() || targets->second.empty()) continue;
            const auto parents = fixture.Related(node, "dillen.force.parent");
            const auto places = parents.size() == 1 ? fixture.Related(parents.front(), "dillen.force.location") : std::vector<Entity>{};
            if (parents.size() != 1 || places.size() != 1 || fixture.Related(node, "dillen.country.force_node", true) != std::vector<Entity>{actor}
                || !fixture.Related(node, "dillen.rebel.force_node", true).empty()
                || fixture.Field(node, "dillen.force.military", "initialized") != Value(true)
                || !NativeWorldInspector::Member(&values, "experience")
                || !NativeWorldInspector::Member(&values, "is_reserve")) continue;
            if (fixture.Related(places.front(), "dillen.country.owns_region", true) != std::vector<Entity>{actor}
                || fixture.Related(places.front(), "dillen.country.controls_region", true) != std::vector<Entity>{actor}) continue;
            source = node;
            parent = parents.front();
            site = places.front();
            targetKey = targets->second.front();
            output << "ROUND9 REFIT CANDIDATE: unit=" << source.value << " source="
                << std::get<std::string>(definition->fields.at("source_key").data) << " target=" << targetKey
                << " graph=" << refitGraph->canonicalName << '\n' << std::flush;
            break;
        }
        Require(static_cast<bool>(source), "no initialized CHI regiment with an enabled frozen refit edge, explicit experience/reserve and usable parent; inputs not fabricated");
        fixture.Commit("refresh_unit_technology_attributes = yes", source, "dillen.force.node",
            "game.technology.unit_attributes", actor, output);
        Require(NativeWorldInspector::Member(&fixture.Field(source, "dillen.force.node", "values"), "technology_components") != nullptr,
            "existing historical component/model producer did not resolve this candidate; missing-source records are not filled by the test");
        const auto quoteCommand = "quote_refit = " + targetKey;
        const auto submitCommand = "submit_refit = " + targetKey;
        Entity duplicate;
        for (const auto node : fixture.Related(actor, "dillen.country.force_node"))
            if (node != parent && fixture.Field(node, "dillen.force.node", "kind") == fixture.Field(parent, "dillen.force.node", "kind"))
            {
                duplicate = node;
                break;
            }
        Require(static_cast<bool>(duplicate), "no second formation for isolated duplicate-key regression");
        kernel::WorldTransaction collision;
        fixture.Set(collision, duplicate, "dillen.force.node", "key", fixture.Field(parent, "dillen.force.node", "key"));
        Require(static_cast<bool>(fixture.runtime.ApplyImmediate(collision, fixture.world.Tick())), "duplicate-key fixture rejected");
        const auto strength = fixture.Field(source, "dillen.force.military", "strength");
        const auto organisation = fixture.Field(source, "dillen.force.military", "organisation");
        const auto history = fixture.Field(source, "dillen.source.initialization", "history");
        fixture.Commit(quoteCommand, source, "dillen.force.node", "game.military.refit", actor, output);
        Require(fixture.Field(source, "dillen.force.military", "strength") == strength
            && fixture.Field(source, "dillen.force.military", "organisation") == organisation
            && fixture.Field(source, "dillen.source.initialization", "history") == history, "quote healed or rewrote provenance");
        const auto beforeSubmit = fixture.Save();
        const auto project = Integer(fixture.Field(actor, "dillen.country.projects", "next_id"));
        fixture.Commit(submitCommand, source, "dillen.force.node", "game.military.refit", actor, output);
        Require(fixture.world.Entities().Find(source) == nullptr, "submit retained the old live leaf");
        Require(Identity(Member(Member(fixture.Project(actor, "production", project), "refit"), "original_parent")) == parent,
            "submission did not retain the original stable parent identity");
        const auto afterSubmit = fixture.Save();
        fixture.Load(beforeSubmit);
        fixture.Commit(submitCommand, source, "dillen.force.node", "game.military.refit", actor, output);
        Require(fixture.Save() == afterSubmit, "submit replay changed identities or paid state");
        const auto cancel = "cancel_refit = " + std::to_string(project);
        const auto beforeCancelManpower = Decimal(Member(fixture.Field(actor, "dillen.country.stockpiles", "amounts"), "manpower"));
        const auto refundable = Decimal(Member(fixture.Project(actor, "production", project), "manpower"));
        fixture.Commit(cancel, actor, "dillen.country", "game.military.refit", actor, output);
        Require(fixture.world.Entities().Find(source) == nullptr
            && std::get<Value::List>(fixture.Field(actor, "dillen.country.projects", "production").data).empty()
            && std::abs(Decimal(Member(fixture.Field(actor, "dillen.country.stockpiles", "amounts"), "manpower"))
                - beforeCancelManpower - refundable) < 0.0011,
            "cancel restored the old leaf, retained the queue, or lost manpower");
        const auto afterCancel = fixture.Save();
        Require(!fixture.Execute(cancel, actor, "dillen.country", "game.military.refit", actor)
            && fixture.Save() == afterCancel, "duplicate cancellation was not atomic");
        fixture.Load(afterSubmit);
        fixture.Commit("production_share = 0.5", actor, "dillen.country", "game.production", actor, output);
        bool invested = false;
        bool repriced = false;
        Value completion(Value::Object{});
        unsigned days = 0;
        for (; days < 120; ++days)
        {
            const auto beforeDay = fixture.Save();
            const auto queued = fixture.Project(actor, "production", project);
            const auto progress = Decimal(Member(queued, "progress"));
            fixture.AdvanceDay();
            completion = fixture.Completion(actor, project);
            const auto pending = fixture.Project(actor, "production", project, false);
            const Value& observed = std::get<Value::Object>(completion.data).empty() ? pending : completion;
            Require(!std::get<Value::Object>(observed.data).empty(), "real daily update lost the project without a completion");
            const auto& quote = Member(Member(observed, "refit"), "quote");
            repriced = repriced || Member(quote, "status") == Value("construction_repriced");
            if (Decimal(Member(observed, "progress")) > progress)
            {
                Require(Decimal(fixture.Field(actor, "dillen.country.daily", "available_ic")) > 0.0,
                    "progress appeared without actual available IC");
                invested = true;
            }
            Require(Decimal(fixture.Field(actor, "dillen.country.projects", "production_left")) >= 0.0, "production overspent IC");
            if (days == 0)
            {
                const auto afterDay = fixture.Save();
                fixture.Load(beforeDay);
                fixture.AdvanceDay();
                Require(fixture.Save() == afterDay, "real daily input/progress/repricing replay diverged");
            }
            if (!std::get<Value::Object>(completion.data).empty()) break;
        }
        Require(days < 120 && invested && repriced,
            "no paid repriced completion within 120 real days; missing IC/resources/input producers remain explicit blockers");
        Require(Member(completion, "state") == Value("ready_military"), "completion was not produced by the real queue");
        const auto completedId = Integer(Member(completion, "id"));
        const auto province = Integer(fixture.Field(site, "dillen.map.geography", "source_id"));
        const auto deploy = "deploy_refit = { project = " + std::to_string(completedId)
            + " province = " + std::to_string(province) + " }";
        const auto beforeDeploy = fixture.Save();
        const auto originalChildren = fixture.Related(parent, "dillen.force.parent", true);
        const auto duplicateChildren = fixture.Related(duplicate, "dillen.force.parent", true);
        fixture.Commit(deploy, actor, "dillen.country", "game.military.refit", actor, output);
        const auto deployed = fixture.Project(actor, "completed", completedId);
        Require(Member(deployed, "state") == Value("deployed") && Identity(Member(deployed, "unit")) == parent
            && Member(deployed, "refit_return") == Value("original_parent"),
            "stable-parent acceptance not exercised: original parent disappeared, moved or failed existing reparent rules");
        const auto children = fixture.Related(parent, "dillen.force.parent", true);
        Require(children.size() == originalChildren.size() + 1
            && fixture.Related(duplicate, "dillen.force.parent", true) == duplicateChildren
            && fixture.world.Entities().Find(source) == nullptr, "return followed a duplicated key or revived old identity");
        const auto afterDeploy = fixture.Save();
        fixture.Load(beforeDeploy);
        fixture.Commit(deploy, actor, "dillen.country", "game.military.refit", actor, output);
        Require(fixture.Save() == afterDeploy, "deployment replay differs in identities, receipts or paid attributes");
        Require(!fixture.Execute(deploy, actor, "dillen.country", "game.military.refit", actor)
            && fixture.Save() == afterDeploy, "second deploy was not rejected atomically");
        fixture.Load(afterDeploy);
        Require(fixture.Save() == afterDeploy, "final save/reload changed authoritative bytes");
        fixture.Load(beforeDeploy);
        kernel::WorldTransaction removedParent;
        removedParent.commands.push_back(kernel::WorldCommand::DestroyEntity(parent));
        Require(static_cast<bool>(fixture.runtime.ApplyImmediate(removedParent, fixture.world.Tick())),
            "isolated original-parent disappearance setup rejected");
        fixture.Commit(deploy, actor, "dillen.country", "game.military.refit", actor, output);
        const auto detached = fixture.Project(actor, "completed", completedId);
        Require(Identity(Member(detached, "unit")) != parent && Identity(Member(detached, "unit")) != duplicate
            && Member(detached, "refit_return") == Value("original_parent_unavailable_or_ineligible")
            && fixture.world.Entities().Find(parent) == nullptr, "missing parent was recreated or resolved by duplicate key");
        const auto afterDetached = fixture.Save();
        fixture.Load(afterDetached);
        Require(fixture.Save() == afterDetached, "detached deployment reload changed authoritative bytes");
        fixture.Load(beforeDeploy);
        const auto amounts = fixture.Field(actor, "dillen.country.stockpiles", "amounts");
        kernel::WorldTransaction unowned;
        const auto ownership = kernel::StableRelationTypeId("dillen.country.owns_region");
        for (const auto ownedProvince : fixture.Related(actor, "dillen.country.owns_region"))
            unowned.commands.push_back(kernel::WorldCommand::RemoveRelation(kernel::StableRelationId(ownership, actor, ownedProvince)));
        fixture.Set(unowned, actor, "dillen.country.lifecycle", "active",
            fixture.Field(actor, "dillen.country.lifecycle", "government_in_exile"));
        fixture.Set(unowned, actor, "dillen.country.projects", "work", completion);
        Require(static_cast<bool>(fixture.runtime.ApplyImmediate(unowned, fixture.world.Tick())), "isolated no-owned-land setup rejected");
        const auto beforeDiscard = fixture.Save();
        fixture.Commit("check_refit_completion = yes", actor, "dillen.country", "game.military.refit", actor, output);
        Require(fixture.Field(actor, "dillen.country.modernization", "refit_completion_discarded") == Value(true)
            && Integer(Member(fixture.Field(actor, "dillen.country.projects", "work"), "remaining")) == 0
            && fixture.Field(actor, "dillen.country.stockpiles", "amounts") == amounts,
            "no-owned-land completion was not discarded or incorrectly refunded stocks");
        const auto afterDiscard = fixture.Save();
        fixture.Load(beforeDiscard);
        fixture.Commit("check_refit_completion = yes", actor, "dillen.country", "game.military.refit", actor, output);
        Require(fixture.Save() == afterDiscard, "discard completion replay diverged");
        output << "ROUND9 PRODUCTION ACCEPTANCE PASS: real source quote/submit, cancellation, "
            << days + 1 << " actual daily IC steps, reprice, ready_military, stable-parent deployment and reload; "
            << "duplicate key, missing parent and no-owned-land completion hook are isolated boundary fixtures using the real completion. "
            << "No injected stockpile, paid level, progress or completion. Not all-world production, automatic deployment, "
            << "historical elimination or modernization-growth acceptance.\n" << std::flush;
    }
    catch (...)
    {
        Require(fixture.Save(session.Runtime()) == live, "isolated failure mutated the live session");
        throw;
    }
    Require(fixture.Save(session.Runtime()) == live, "isolated acceptance mutated the live session");
}

}
