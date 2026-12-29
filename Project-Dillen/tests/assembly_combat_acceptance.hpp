#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>
#include "runtime_persistence.hpp"
#include "fixed_point.hpp"
#include "gui_asset_catalog.hpp"
#include "gui_query_publisher.hpp"
#include "gui_text_publisher.hpp"
#include "localisation_csv.hpp"
#include "standalone_session.hpp"

namespace dillen::tests::assembly_combat {

using Entity = kernel::EntityId;
using Value = kernel::MechanismValue;
using Object = Value::Object;
using Integer = std::int64_t;

inline void Require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
}

inline void Equal(double actual, double expected, const char* field)
{
    Require(std::abs(actual - expected) < 1e-8, std::string(field) + " actual=" + std::to_string(actual)
        + " expected=" + std::to_string(expected));
}

struct Division
{
    Entity unit;
    std::vector<Entity> regiments;
    double strength = 0.0;
    double organisation = 0.0;
    bool led = false;
};

struct Combatants
{
    Entity attacker;
    Entity defender;
    Division attack;
    Division defence;
};

struct Scenario
{
    runtime::KernelRuntime& engine;
    kernel::AlgorithmExecutionPolicy policy;
    host::StandaloneSession& session;
    const presentation::GuiAssetCatalog& guiAssets;
    const presentation::LocalisationCsvCatalog& localisation;

    template<typename Type>
    const Type& Field(Entity subject, const char* type, const char* key) const
    {
        const auto component = kernel::StableComponentTypeId(type);
        const auto slot = engine.Catalog().ResolveComponentFieldSlot(component, 1, key);
        const auto* value = slot ? engine.Query().Components().FindField(subject, component, *slot) : nullptr;
        const auto* result = value ? std::get_if<Type>(&value->data) : nullptr;
        Require(result != nullptr, std::string(type) + "." + key + " missing on " + std::to_string(subject.value));
        return *result;
    }

    static double Attribute(const kernel::FrozenRuntimeCatalog& catalog, const Value& reference, const char* key)
    {
        const auto& target = std::get<kernel::MechanismReference>(reference.data);
        Require(target.kind == kernel::MechanismReferenceKind::StaticDefinition, key);
        const kernel::StaticDefinitionId definition{target.value};
        const auto slot = catalog.ResolveStaticDefinitionFieldSlot(definition, key);
        const auto* value = slot ? catalog.FindStaticDefinitionValue(definition, *slot) : nullptr;
        if (!value || std::holds_alternative<std::monostate>(value->data)) return 0.0;
        return std::get<double>(value->data);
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

    runtime::SemanticEffectArguments Arguments(Entity subject, std::initializer_list<Entity> roles) const
    {
        runtime::SemanticEffectArguments arguments;
        arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            Reference(subject).type, subject.value, {}};
        for (const auto role : roles) arguments.roles.push_back(std::vector<kernel::MechanismReference>{Reference(role)});
        return arguments;
    }

    bool Eligible(const char* name, const runtime::SemanticEffectArguments& arguments) const
    {
        const auto program = kernel::StableContextProgramId(name);
        const auto result = engine.QueryContextPredicate(program, kernel::StableContextPredicateId(program, "trigger"),
            arguments, policy);
        using Outcome = kernel::AlgorithmSemanticPredicateOutcome;
        Require(result.outcome != Outcome::Fault, std::string(name) + " trigger: " + result.message);
        return result.outcome == Outcome::Match;
    }

    void Apply(const char* name, const runtime::SemanticEffectArguments& arguments) const
    {
        const auto revision = engine.Query().Revision();
        const auto result = engine.ApplyContextProgram(kernel::StableContextProgramId(name), std::nullopt,
            arguments, engine.Query().Tick(), policy);
        Require(result && engine.Query().Revision() > revision, std::string(name) + " status="
            + std::to_string(static_cast<int>(result.status)) + " " + result.precondition.message
            + " " + result.effects.message);
    }

    Integer Skill(Entity unit) const
    {
        const auto leaders = Related(unit, "dillen.force.commander");
        Require(leaders.size() <= 1, "ambiguous division commander");
        if (leaders.empty()) return 0;
        return std::get<Integer>(Field<Object>(leaders.front(), "dillen.commander.state", "values").at("skill").data);
    }

    bool Ready(Entity unit) const
    {
        return Related(unit, "dillen.battle.member", true).empty()
            && Related(unit, "dillen.force.carried_by").empty()
            && Field<std::string>(unit, "dillen.force.movement", "status") != "moving"
            && !Field<bool>(unit, "dillen.force.movement", "withdrawing");
    }

    std::vector<Division> Roster(Entity country) const
    {
        std::vector<Division> result;
        if (!Field<bool>(country, "dillen.country.lifecycle", "active")) return result;
        for (const auto unit : Related(country, "dillen.country.force_node"))
        {
            if (Field<std::string>(unit, "dillen.force.node", "kind") != "division" || !Ready(unit)
                || Related(unit, "dillen.force.location").size() != 1) continue;
            Division choice{unit, Related(unit, "dillen.force.parent", true)};
            if (choice.regiments.empty()) continue;
            double width = 0.0;
            double attack = 0.0;
            bool available = true;
            for (const auto regiment : choice.regiments)
            {
                if (Field<std::string>(regiment, "dillen.force.node", "kind") != "regiment" || !Ready(regiment)
                    || !Field<bool>(regiment, "dillen.force.military", "initialized")
                    || Field<double>(regiment, "dillen.force.military", "strength") <= 0.0
                    || Field<double>(regiment, "dillen.force.military", "organisation") <= 2.0)
                {
                    available = false;
                    break;
                }
                const auto& definition = Field<Object>(regiment, "dillen.force.node", "values").at("type");
                width += Attribute(engine.Catalog(), definition, "combat_width");
                attack += Attribute(engine.Catalog(), definition, "soft_attack");
                choice.strength += Field<double>(regiment, "dillen.force.military", "strength");
            }
            if (!available || width <= 0.0 || attack < 2.0) continue;
            choice.led = Skill(unit) > 0;
            result.push_back(std::move(choice));
        }
        std::stable_sort(result.begin(), result.end(), [](const Division& first, const Division& second) {
            return first.led != second.led ? first.led : first.strength > second.strength;
        });
        return result;
    }

    bool EmptyLand(Entity region) const
    {
        return Field<Integer>(region, "dillen.map.geography", "is_sea") == 0
            && Field<bool>(region, "dillen.map.geography", "has_position")
            && Related(region, "dillen.battle.field", true).empty()
            && Related(region, "dillen.force.location", true).empty();
    }

    Entity Battlefield(Entity country) const
    {
        for (const auto region : Related(country, "dillen.country.controls_region"))
            if (EmptyLand(region)) return region;
        return {};
    }

    std::pair<Entity, Entity> MarchBorder(Entity attacker, Entity defender) const
    {
        const auto controls = "dillen.country.controls_region";
        const auto available = [&](Entity region) {
            return EmptyLand(region) && Related(region, "dillen.rebel.controls_region", true).empty()
                && Related(region, "dillen.country.capital_region", true).empty()
                && Related(region, controls, true).size() == 1;
        };
        const auto coordinate = [&](Entity region, const char* field) {
            return Field<double>(region, "dillen.map.geography", field);
        };
        Entity origin{}, destination{};
        double shortest = 0.0;
        bool natural = false;
        std::vector<Entity> holders{defender, attacker};
        const auto country = kernel::StableEntityTypeId("dillen.country");
        for (const auto& [entity, record] : engine.Query().Entities().All())
            if (record.type == country && entity != defender && entity != attacker) holders.push_back(entity);
        for (const auto holder : holders)
        {
            for (const auto target : Related(holder, controls))
            {
                if (!available(target)) continue;
                auto crossings = Related(target, "dillen.map.connection");
                const auto inbound = Related(target, "dillen.map.connection", true);
                crossings.insert(crossings.end(), inbound.begin(), inbound.end());
                for (const bool incoming : {false, true})
                {
                    for (const auto start : Related(target, "dillen.map.borders", incoming))
                    {
                        if (std::find(crossings.begin(), crossings.end(), start) != crossings.end() || !available(start)) continue;
                        const auto controller = Related(start, controls, true).front();
                        const bool frontier = controller == attacker && holder == defender;
                        if (!frontier && (natural || controller != holder)) continue;
                        const auto horizontal = std::abs(coordinate(start, "center_x") - coordinate(target, "center_x"));
                        const auto distance = std::hypot(std::min(horizontal, coordinate(start, "wrap_width") - horizontal),
                            coordinate(start, "center_y") - coordinate(target, "center_y"));
                        if (distance <= 0.0 || (frontier == natural && origin.value && distance >= shortest)) continue;
                        origin = start;
                        destination = target;
                        shortest = distance;
                        natural = frontier;
                    }
                }
            }
            if (natural) break;
        }
        Require(origin.value && destination.value, "no unoccupied adjacent land provinces for combat march");
        const auto control = [&](Entity region, Entity country) {
            if (Related(region, controls, true) != std::vector<Entity>{country})
                Apply("dillen.military.actor.country.controller::assign", Arguments(region, {country}));
            Require(Related(region, controls, true) == std::vector<Entity>{country}, "combat march controller setup");
        };
        control(origin, attacker);
        control(destination, defender);
        return {origin, destination};
    }

    Entity Candidate(Entity country, const Division& division) const
    {
        if (division.led) return {};
        for (const auto person : Related(country, "dillen.commander.country", true))
        {
            const auto& values = Field<Object>(person, "dillen.commander.state", "values");
            const auto* skill = values.get("skill");
            if (!skill || std::get<Integer>(skill->data) <= 0
                || !Related(person, "dillen.force.commander", true).empty()) continue;
            if (Eligible("dillen.commander.assignment::assign", Arguments(division.unit, {country, person})))
                return person;
        }
        return {};
    }

    void Position(const Division& attack, const Division& defence, Entity region,
        kernel::WorldTransaction& undo, Entity origin = {}) const
    {
        const auto location = kernel::StableRelationTypeId("dillen.force.location");
        kernel::WorldTransaction setup;
        const auto place = [&](Entity unit, Entity position) {
            const auto previous = Related(unit, "dillen.force.location");
            Require(previous.size() <= 1, "ambiguous original location");
            if (!previous.empty())
            {
                if (previous.front() == position) return;
                setup.commands.push_back(kernel::WorldCommand::RemoveRelation(
                    kernel::StableRelationId(location, unit, previous.front())));
            }
            setup.commands.push_back(kernel::WorldCommand::AddRelation(location, unit, position));
            undo.commands.push_back(kernel::WorldCommand::RemoveRelation(kernel::StableRelationId(location, unit, position)));
            if (!previous.empty())
                undo.commands.push_back(kernel::WorldCommand::AddRelation(location, unit, previous.front()));
        };
        for (const auto* side : {&attack, &defence})
        {
            const auto position = side == &attack && origin.value ? origin : region;
            place(side->unit, position);
            for (const auto regiment : side->regiments) place(regiment, position);
        }
        Require(static_cast<bool>(engine.ApplyImmediate(setup, engine.Query().Tick())), "combat location setup failed");
    }

    double DefenceModifier(Entity country) const
    {
        const auto& events = Field<Object>(country, "dillen.country.modifier_inputs", "event_sources");
        double modifier = 0.0;
        for (const auto& entry : events) modifier += Attribute(engine.Catalog(), entry.second, "leader_defence");
        const auto& triggered = Field<Object>(country, "dillen.country.political_values", "triggered_fields");
        const auto& defence = std::get<Object>(triggered.at("leader_defence").data);
        Require(std::get<bool>(defence.at("complete").data), "incomplete leader_defence evaluation");
        return modifier + std::get<double>(defence.at("total").data);
    }

    std::pair<Integer, Integer> CheckSide(Entity source, Entity target, double leaderDefence, const char* defenceStat) const
    {
        const auto& own = Field<Object>(source, "dillen.force.military", "combat_values");
        const auto& other = Field<Object>(target, "dillen.force.military", "combat_values");
        const auto number = [](const Object& values, const char* key) {
            const auto* entry = values.get(key);
            const auto* result = entry ? std::get_if<double>(&entry->data) : nullptr;
            Require(result != nullptr, std::string("missing combat decimal ") + key);
            return *result;
        };
        const auto integer = [](const Object& values, const char* key) {
            const auto* entry = values.get(key);
            const auto* result = entry ? std::get_if<Integer>(&entry->data) : nullptr;
            Require(result != nullptr, std::string("missing combat integer ") + key);
            return *result;
        };
        const auto milli = [](double value) -> Integer { return std::llround(value * 1000.0); };
        const auto stored = [](Integer value) {
            double result = 0.0;
            Require(static_cast<bool>(kernel::InternalToStorage(value * (kernel::kDecimalInternalScale / 1000), result)),
                "combat efficiency cannot be stored");
            return result;
        };
        const auto points = Skill(source);
        Equal(number(own, "leader_skill"), static_cast<double>(points), "division commander skill");
        Equal(number(own, "leader_impact"), 0.05, "combat leader impact");
        const auto& traits = std::get<Object>(own.at("land_traits").data);
        const auto bonus = (points * milli(number(own, "leader_impact")) + integer(traits, "leader"))
            * milli(1.0 + leaderDefence) / 1000;
        Require(integer(own, "leader_bonus_milli") == bonus, "division commander and trait bonus");
        Equal(number(own, "leader_bonus"), stored(bonus), "division commander bonus");
        const auto efficiency = [&](const char* base, const char* effective) {
            const auto initial = integer(own, base);
            const auto expected = initial * std::max<Integer>(10, 1000 + bonus) / 1000;
            Require(initial > 0 && integer(own, effective) == expected, std::string("combat efficiency: ") + effective);
            return expected;
        };
        const auto attack = efficiency("attack_base_milli", "attack_efficiency_milli");
        const auto defence = efficiency("defence_base_milli", "defence_efficiency_milli");
        Equal(number(own, "efficiency"), stored(defence), "reported defence efficiency");
        const auto softness = milli(number(other, "softness"));
        const auto power = milli(number(own, "hard_attack")) * (1000 - softness) / 1000
            + milli(number(own, "soft_attack")) * softness / 1000;
        const auto fire = attack * power / 1000;
        Require(fire > 0 && number(other, defenceStat) * integer(other, "defence_efficiency_milli") > 0,
            "both divisions must contribute fire and defence");
        return {fire / 1000, fire / 1000 + (fire % 1000 >= 10 ? 1 : 0)};
    }

    double Total(const Division& division, const char* key) const
    {
        double total = 0.0;
        for (const auto regiment : division.regiments)
            total += Field<double>(regiment, "dillen.force.military", key);
        return total;
    }

    void CheckScores(Entity battle, Entity defender) const
    {
        std::vector<presentation_contract::PresentationAsset> assets;
        for (const auto& asset : session.PresentationAssets())
            if (asset.canonicalName == "dillen.assembly.map.contacts"
                || asset.canonicalName == "dillen.assembly.military.battle_scores"
                || asset.canonicalName == "dillen.assembly.military.battle_selection"
                || asset.canonicalName == "dillen.assembly.military.battle_text"
                || asset.canonicalName == "dillen.assembly.military.battle_detail")
                assets.push_back(asset);
        adapter::GuiQueryPublisher readings;
        std::string message;
        if (!readings.Bind(assets, session.Catalog(), message)) throw std::runtime_error(message);
        auto local = guiAssets.CreateDataStore();
        auto& data = *local.Registry();
        data.Set("military.battle.selected", std::to_string(battle.value));
        const auto setHour = [&](Integer hour) {
            const auto component = kernel::StableComponentTypeId("dillen.battle.state");
            const auto slot = engine.Catalog().ResolveComponentFieldSlot(component, 1, "hours");
            Require(slot.has_value(), "combat hour schema");
            kernel::WorldTransaction setup;
            setup.commands.push_back(kernel::WorldCommand::SetComponentField(battle, component, *slot, Value(hour)));
            Require(static_cast<bool>(engine.ApplyImmediate(setup, engine.Query().Tick())), "combat hour boundary setup");
        };
        for (const Integer hour : {1, 4})
        {
            if (hour == 4) setHour(hour);
            readings.Publish(engine.Query(), engine.Catalog(), {{"player", {kernel::QuerySubjectKind::Entity, defender.value}}},
                data, policy, {}, &session.StaticDefinitions());
            for (const auto& [name, result] : readings.Results())
            {
                const bool otherDomain = name == "military.battle.air_rows" || name == "military.battle.parts"
                    || name == "military.battle.structures" || name == "military.battle.stores"
                    || name == "military.battle.output" || name == "military.battle.positioning";
                if (otherDomain)
                {
                    Require(result.items.empty() && (result || result.status == runtime::QueryEvaluationStatus::Empty
                        || result.status == runtime::QueryEvaluationStatus::Missing),
                        "unexpected naval or air projection during land battle: " + name + " " + result.message);
                }
                else Require(static_cast<bool>(result), name + " status="
                    + std::to_string(static_cast<int>(result.status)) + " " + result.message);
            }
            const auto* row = data.FindStableListItem("military.battles", battle.value);
            Require(row && row->Find("has_marker") && row->Find("score") && row->Find("frame")
                && row->Find("attacker_share_milli"), "battle score projection missing");
            const auto score = presentation::gui::GuiDataValueToNumber(*row->Find("score"));
            const auto frame = presentation::gui::GuiDataValueToNumber(*row->Find("frame"));
            const auto share = presentation::gui::GuiDataValueToNumber(*row->Find("attacker_share_milli"));
            Require(presentation::gui::GuiDataValueToBool(*row->Find("has_marker")) == (hour >= 4)
                && score >= 0 && score <= 100 && score == std::floor(share / 10)
                && frame == (share > 660 ? 2 : share > 330 ? 1 : 0),
                "battle marker age, score or colour mismatch");
            const auto* members = data.FindList("military.battle.members");
            const auto* progress = data.Find("military.battle.view.progress");
            Require(members && members->items.size() >= 2 && progress, "selected battle panel missing sides or progress");
            Equal(presentation::gui::GuiDataValueToNumber(*progress), score / 100, "battle panel progress");
            std::cout << "ASSEMBLY_COMBAT_MARKER boundary_hour=" << hour << " score=" << score << " frame=" << frame
                << " members=" << members->items.size() << std::endl;
        }
        Require(data.ResolveBool("military.fight.available") && data.ResolveBool("military.battle.view.available"),
            "combat window visibility");
        adapter::GuiTextPublisher text;
        if (!text.Bind(assets, message)) throw std::runtime_error(message);
        text.Publish(data, [&](std::string_view key) -> std::optional<std::string> {
            const auto* entry = localisation.Find(key);
            if (!entry || !entry->valid) return {};
            return presentation::ExpandLocalisationNewlines(entry->text);
        });
        std::size_t titles = 0, tactics = 0, units = 0;
        for (const auto& command : guiAssets.Interpreter().BuildTextCommands("combat", data.MakeLayoutContext()))
        {
            if (!command.definition || command.text.empty()) continue;
            if (command.definition->name == "label_battlename") ++titles;
            if (command.definition->name == "tactic_name") ++tactics;
        }
        std::size_t slots = 0;
        const auto* roster = data.FindList("military.battle.members");
        Require(roster != nullptr, "missing battle roster");
        for (const auto& widget : guiAssets.Interpreter().ResolveWindowLayout("combat", data.MakeLayoutContext()))
        {
            if (!widget.visible || !widget.definition || widget.definition->dataSource != "military.battle.members") continue;
            const auto& list = *widget.definition;
            const auto* filter = data.Find(list.itemFilterValueSource);
            Require(filter && list.templateName == "division_option", "missing combat list filter or template");
            ++slots;
            for (const auto& member : roster->items)
                if (const auto* slot = member.Find(list.itemFilterField); slot && *slot == *filter) ++units;
        }
        std::cout << "ASSEMBLY_COMBAT_WINDOW titles=" << titles << " tactics=" << tactics << " units=" << units << std::endl;
        Require(titles == 1 && tactics == 2 && slots == 4 && units == roster->items.size(), "combat window title, tactics or side templates");
        setHour(1);
    }

    void Advance(Entity battle, Entity defender, const Division& attack, const Division& defence) const
    {
        const auto state = "dillen.battle.state";
        const auto ledger = "dillen.battle.resolution";
        const auto counter = [&](const char* key) { return Field<Integer>(battle, state, key); };
        Require(counter("hours") == 0 && counter("shot_count") == 0 && counter("hit_count") == 0
            && Field<std::string>(battle, state, "status") == "active"
            && Field<std::string>(battle, ledger, "record_state") == "recording", "expected a new recorded land battle");
        Equal(Field<double>(battle, ledger, "attacker_initial_strength"), attack.strength, "initial attacking strength");
        Equal(Field<double>(battle, ledger, "defender_initial_strength"), defence.strength, "initial defending strength");
        const auto combat = kernel::StableAlgorithmId("dillen.combat.tick");
        std::string firstAttack;
        std::string firstDefence;
        const auto standing = [&](Entity unit) {
            const auto& values = Field<Object>(unit, "dillen.force.military", "combat_values");
            const auto* strength = values.get("front_strength");
            const auto* organisation = values.get("mean_organisation");
            return strength && organisation && std::get<double>(strength->data) >= 0.1
                && std::get<double>(organisation->data) >= 1.0
                && !Field<bool>(unit, "dillen.force.movement", "withdrawing")
                && Related(unit, "dillen.battle.member", true) == std::vector<Entity>{battle};
        };
        for (Integer hour = 1; hour <= 2; ++hour)
        {
            const bool opposed = hour == 1 || (standing(attack.unit) && standing(defence.unit));
            const auto shots = counter("shot_count");
            const auto hits = counter("hit_count");
            const auto nextTick = engine.Query().Tick() + 1;
            const auto result = engine.RunTick(nextTick);
            Require(result && engine.Query().Tick() == nextTick, "world hour failed");
            std::size_t invocations = 0;
            for (const auto& invocation : engine.LastTickAlgorithms().invocations)
            {
                if (invocation.algorithm != combat) continue;
                ++invocations;
                Require(static_cast<bool>(invocation), "dillen.combat.tick fault="
                    + std::to_string(static_cast<int>(invocation.faultCode))
                    + " line=" + std::to_string(invocation.sourceSpan.begin.line) + " " + invocation.message);
            }
            Require(invocations == 1 && counter("hours") == hour && Field<std::string>(battle, state, "status") == "active",
                "land battle did not advance exactly once at hour " + std::to_string(hour));
            Require(counter("shot_count") > 0 && counter("shot_count") >= shots && counter("hit_count") >= hits
                && counter("hit_count") - hits <= counter("shot_count") - shots, "invalid land battle counters");
            const auto& tactics = Field<Object>(battle, state, "tactics");
            const auto selected = [&](const char* key) {
                const auto* entry = tactics.get(key);
                const auto* name = entry ? std::get_if<std::string>(&entry->data) : nullptr;
                Require(name && name->empty() == !opposed, std::string("unexpected tactic availability: ") + key);
                return *name;
            };
            const auto attackName = selected("attacker_tactic");
            const auto defenceName = selected("defender_tactic");
            for (const auto* key : {"attacker", "defender", "combat_width", "movement_speed"})
            {
                const auto* value = tactics.get(key);
                Require(value && std::holds_alternative<double>(value->data), std::string("missing tactic modifier ") + key);
                if (!opposed) Equal(std::get<double>(value->data), 0.0, "orphan tactic modifier");
            }
            if (hour == 1)
            {
                firstAttack = attackName;
                firstDefence = defenceName;
                std::cout << "ASSEMBLY_COMBAT_TACTICS attacker=" << attackName << " defender=" << defenceName << std::endl;
                Require(Skill(attack.unit) > 0 || Skill(defence.unit) > 0, "missing skilled division commander");
                const auto assault = CheckSide(attack.unit, defence.unit, 0.0, "defensiveness");
                const auto counterfire = CheckSide(defence.unit, attack.unit,
                    Skill(defence.unit) > 0 ? DefenceModifier(defender) : 0.0, "toughness");
                const auto volley = counter("shot_count") - shots;
                Require(volley >= assault.first + counterfire.first && volley <= assault.second + counterfire.second,
                    "first-hour shots do not match both divisions' attack after stochastic rounding");
                CheckScores(battle, defender);
            }
            else if (opposed) Require(firstAttack == attackName && firstDefence == defenceName, "premature tactical reroll");
            else std::cout << "ASSEMBLY_COMBAT_TACTICS disengaged=cleared" << std::endl;
            const auto attackerLoss = attack.strength - Total(attack, "strength");
            const auto defenderLoss = defence.strength - Total(defence, "strength");
            const auto organisationLoss = attack.organisation + defence.organisation
                - Total(attack, "organisation") - Total(defence, "organisation");
            Equal(Field<double>(battle, state, "strength_loss"), attackerLoss + defenderLoss, "strength settlement");
            Equal(Field<double>(battle, state, "organisation_loss"), organisationLoss, "organisation settlement");
            Equal(Field<double>(battle, ledger, "attacker_actual_loss"), attackerLoss, "attacker loss ledger");
            Equal(Field<double>(battle, ledger, "defender_actual_loss"), defenderLoss, "defender loss ledger");
            Require(counter("hit_count") == 0 || (attackerLoss + defenderLoss > 0.0 && organisationLoss > 0.0),
                "land hits caused no settlement");
            for (const auto* side : {&attack, &defence})
            {
                Equal(Total(*side, "pending_strength"), 0.0, "unsettled strength");
                Equal(Total(*side, "pending_organisation"), 0.0, "unsettled organisation");
            }
            std::cout << "ASSEMBLY_COMBAT_HOUR hour=" << hour << " shots=" << counter("shot_count")
                << " hits=" << counter("hit_count") << " strength_loss=" << attackerLoss + defenderLoss
                << " organisation_loss=" << organisationLoss << std::endl;
        }
    }

    void MarchHour() const
    {
        const auto nextTick = engine.Query().Tick() + 1;
        const auto result = engine.RunTick(nextTick);
        const auto movement = kernel::StableAlgorithmId("dillen.force.movement.tick");
        const auto combat = kernel::StableAlgorithmId("dillen.combat.tick");
        std::size_t movementCalls = 0;
        std::size_t combatCalls = 0;
        for (const auto& invocation : engine.LastTickAlgorithms().invocations)
        {
            if (invocation.algorithm == movement) ++movementCalls;
            else if (invocation.algorithm == combat) ++combatCalls;
            else continue;
            Require(static_cast<bool>(invocation), std::string(invocation.algorithm == movement ? "movement" : "combat")
                + " march fault=" + std::to_string(static_cast<int>(invocation.faultCode))
                + " line=" + std::to_string(invocation.sourceSpan.begin.line) + " " + invocation.message);
        }
        Require(result && engine.Query().Tick() == nextTick && movementCalls == 1 && combatCalls == 1,
            "expected one movement and combat tick per march hour");
    }

    void Reinforce(Entity battle, Entity region, Entity defender, const Division& attack) const
    {
        const auto crew = Roster(defender);
        const auto join = "dillen.combat.join::defender";
        for (const auto& division : crew)
        {
            if (Related(battle, "dillen.battle.defender").size() >= 5) break;
            kernel::WorldTransaction undo;
            Position(attack, division, region, undo);
            const auto orders = Arguments(division.unit, {defender, battle});
            if (!Eligible(join, orders))
            {
                if (!undo.commands.empty())
                    Require(static_cast<bool>(engine.ApplyImmediate(undo, engine.Query().Tick())), "restore ineligible reinforcement");
                continue;
            }
            Apply(join, orders);
            Require(!Eligible(join, orders), "duplicate reinforcement accepted");
        }
        Require(Related(battle, "dillen.battle.defender").size() == 5, "expected five defending divisions");
        MarchHour();
        const auto& work = Field<Object>(battle, "dillen.battle.resolution", "work");
        Require(work.count("stacking"), "land battle did not price crowding");
        const auto& crowd = std::get<Object>(work.at("stacking").data);
        const auto attackers = std::get<Integer>(crowd.at("attacker").data);
        const auto defenders = std::get<Integer>(crowd.at("defender").data);
        std::cout << "ASSEMBLY_COMBAT_CROWD directions=1 divisions=1/5 penalties=" << attackers << "/" << defenders << std::endl;
        Require(attackers == 0 && defenders == 100, "incorrect one-direction stacking penalty");
    }

    void March(const Combatants& sides) const
    {
        const auto border = MarchBorder(sides.attacker, sides.defender);
        const auto origin = border.first;
        const auto destination = border.second;
        kernel::WorldTransaction undo;
        Position(sides.attack, sides.defence, destination, undo, origin);
        const auto unit = sides.attack.unit;
        const auto garrison = sides.defence.unit;
        const auto movement = "dillen.force.movement";
        const auto state = "dillen.battle.state";
        const auto status = [&] { return Field<std::string>(unit, movement, "status"); };
        const auto battles = [&] { return Related(destination, "dillen.battle.field", true); };
        const auto cooldown = [&] {
            const auto* ready = Field<Object>(unit, "dillen.force.node", "values").get("attack_ready_at");
            return ready ? std::get<Integer>(ready->data) : Integer{0};
        };
        const auto initialCooldown = cooldown();
        const auto stationed = [&](const Division& division, Entity region) {
            const auto present = [&](Entity member) {
                return Related(member, "dillen.force.location") == std::vector<Entity>{region};
            };
            return present(division.unit) && std::all_of(division.regiments.begin(), division.regiments.end(), present);
        };
        const auto separated = [&] {
            Require(stationed(sides.attack, origin) && stationed(sides.defence, destination)
                && battles().empty() && Related(unit, "dillen.battle.member", true).empty()
                && Related(garrison, "dillen.battle.member", true).empty()
                && Related(destination, "dillen.country.controls_region", true) == std::vector<Entity>{sides.defender},
                "premature engagement or change of control before arrival");
        };
        separated();
        std::cout << "ASSEMBLY_COMBAT_MARCH_START origin=" << Field<Integer>(origin, "dillen.map.geography", "source_id")
            << " destination=" << Field<Integer>(destination, "dillen.map.geography", "source_id")
            << " units=" << unit.value << "," << garrison.value << std::endl;
        const auto order = Arguments(unit, {sides.attacker, destination});
        Require(Eligible("dillen.force.movement::move", order), "player move to enemy province rejected");
        Apply("dillen.force.movement::move", order);
        Require(status() == "moving" && Field<Integer>(unit, movement, "steps") == 0
            && Field<kernel::MechanismReference>(unit, movement, "actor") == Reference(sides.attacker),
            "player order did not start a march");
        const auto& route = Field<Value::List>(unit, movement, "route");
        Require(route.size() == 1, "expected one traversable land border");
        const auto& step = std::get<Object>(route.front().data);
        const auto length = std::get<double>(step.at("length").data);
        const auto speed = Field<double>(unit, movement, "speed");
        Require(std::get<kernel::MechanismReference>(step.at("province").data) == Reference(destination)
            && length > 0.0 && speed > 0.0, "invalid player march leg");
        const auto world = kernel::StableEntityId(kernel::StableEntityDefinitionId(
            kernel::StableEntityTypeId("dillen.world.state"), "dillen.world.initial_state"));
        const auto contact = Arguments(unit, {sides.attacker, garrison, world});
        Require(Eligible("dillen.combat::land", contact), "opening supply receipt blocked forward contact");
        const auto supply = kernel::StableComponentTypeId("dillen.supply.unit");
        const auto configure = [&](bool settled, Integer day, Object amounts) {
            kernel::WorldTransaction update;
            const auto set = [&](const char* name, Value value) {
                const auto slot = engine.Catalog().ResolveComponentFieldSlot(supply, 1, name);
                Require(slot.has_value(), std::string("missing supply field ") + name);
                update.commands.push_back(kernel::WorldCommand::SetComponentField(unit, supply, *slot, std::move(value)));
            };
            set("settled", Value(settled));
            set("demand_day", Value(day));
            set("satisfaction", Value(std::move(amounts)));
            Require(static_cast<bool>(engine.ApplyImmediate(update, engine.Query().Tick())), "supply scenario setup failed");
        };
        const auto openingSettled = Field<bool>(unit, "dillen.supply.unit", "settled");
        const auto openingDemandDay = Field<Integer>(unit, "dillen.supply.unit", "demand_day");
        const auto amounts = Field<Object>(unit, "dillen.supply.unit", "satisfaction");
        configure(true, 0, {{"supplies", Value(0.0)}});
        Require(!Eligible("dillen.combat::land", contact), "zero receipt admitted forward contact");
        configure(false, 0, {});
        Require(!Eligible("dillen.combat::land", contact), "unfinished receipt treated as opening supply");
        configure(true, 0, {{"supplies", Value(0.001)}});
        Require(Eligible("dillen.combat::land", contact), "smallest positive receipt blocked contact");
        configure(openingSettled, openingDemandDay, amounts);
        Require(Eligible("dillen.combat::land", contact), "opening supply receipt not restored after gate checks");
        separated();
        MarchHour();
        const auto covered = Field<double>(unit, movement, "progress");
        Require(status() == "moving" && Field<Integer>(unit, movement, "steps") == 0
            && Field<Value::List>(unit, movement, "route").size() == 1
            && covered >= 0.0 && covered <= length && stationed(sides.attack, origin) && stationed(sides.defence, destination),
            "lookahead consumed the route or entered a defended province");
        const auto contacts = battles();
        Require(contacts.size() == 1, "lookahead did not open exactly one battle");
        const auto battle = contacts.front();
        Require(Related(battle, "dillen.battle.attacker") == std::vector<Entity>{unit}
            && Related(battle, "dillen.battle.defender") == std::vector<Entity>{garrison}
            && Related(unit, "dillen.battle.member", true) == contacts
            && Related(garrison, "dillen.battle.member", true) == contacts
            && Related(destination, "dillen.country.controls_region", true) == std::vector<Entity>{sides.defender}
            && Field<std::string>(battle, state, "status") == "active", "invalid automatic land engagement");
        Require(cooldown() > initialCooldown, "contact did not set attack cooldown");
        if (Field<Integer>(battle, state, "hours") == 0) MarchHour();
        const auto shots = Field<Integer>(battle, state, "shot_count");
        Require(battles() == contacts && Field<Integer>(battle, state, "hours") == 1 && shots > 0,
            "automatic battle did not settle its first hour exactly once");
        std::cout << "ASSEMBLY_COMBAT_MARCH ticks=1 battle=" << battle.value
            << " length=" << length << " initial_speed=" << speed << " covered=" << covered
            << " hours=1 shots=" << shots << std::endl;
    }

    std::optional<Combatants> Engage(Entity world, Entity attacker, Entity defender) const
    {
        const auto attacks = Roster(attacker);
        const auto defences = Roster(defender);
        if (attacks.empty() || defences.empty()) return std::nullopt;
        const auto region = Battlefield(defender);
        if (!region.value) return std::nullopt;
        for (auto attack : attacks)
        {
            const auto leader = Candidate(attacker, attack);
            for (auto defence : defences)
            {
                const auto opponent = Candidate(defender, defence);
                if (!attack.led && !leader.value && !defence.led && !opponent.value) continue;
                const auto arguments = Arguments(attack.unit, {attacker, defence.unit, world});
                kernel::WorldTransaction undo;
                Position(attack, defence, region, undo);
                if (!Eligible("dillen.combat::land", arguments))
                {
                    Require(static_cast<bool>(engine.ApplyImmediate(undo, engine.Query().Tick())), "combat location rollback");
                    continue;
                }
                std::cout << "ASSEMBLY_COMBAT_START attacker=" << Field<std::string>(attacker, "dillen.country.identity", "source_tag")
                    << " defender=" << Field<std::string>(defender, "dillen.country.identity", "source_tag")
                    << " province=" << Field<Integer>(region, "dillen.map.geography", "source_id")
                    << " units=" << attack.unit.value << "," << defence.unit.value << std::endl;
                if (leader.value) Apply("dillen.commander.assignment::assign", Arguments(attack.unit, {attacker, leader}));
                if (opponent.value) Apply("dillen.commander.assignment::assign", Arguments(defence.unit, {defender, opponent}));
                if (leader.value) Require(Related(attack.unit, "dillen.force.commander") == std::vector<Entity>{leader},
                    "attacking commander not assigned");
                if (opponent.value) Require(Related(defence.unit, "dillen.force.commander") == std::vector<Entity>{opponent},
                    "defending commander not assigned");
                attack.organisation = Total(attack, "organisation");
                defence.organisation = Total(defence, "organisation");
                std::cout << "ASSEMBLY_COMBAT_LEADERS attacker_skill=" << Skill(attack.unit)
                    << " defender_skill=" << Skill(defence.unit) << std::endl;
                Apply("dillen.combat::land", arguments);
                const auto battles = Related(region, "dillen.battle.field", true);
                Require(battles.size() == 1, "land command did not create exactly one battle");
                const auto battle = battles.front();
                Require(Related(battle, "dillen.battle.attacker") == std::vector<Entity>{attack.unit}
                    && Related(battle, "dillen.battle.defender") == std::vector<Entity>{defence.unit},
                    "unexpected land battle participants");
                Require(!Eligible("dillen.combat::land", arguments), "duplicate engagement accepted");
                Advance(battle, defender, attack, defence);
                Reinforce(battle, region, defender, attack);
                return Combatants{attacker, defender, std::move(attack), std::move(defence)};
            }
        }
        return std::nullopt;
    }

    Combatants Run() const
    {
        Entity world{};
        std::vector<Entity> wars;
        for (const auto& [entity, record] : engine.Query().Entities().All())
        {
            if (record.type == kernel::StableEntityTypeId("dillen.world.state"))
            {
                Require(!world.value, "ambiguous world");
                world = entity;
            }
            if (record.type == kernel::StableEntityTypeId("dillen.war")) wars.push_back(entity);
        }
        Require(world.value && !wars.empty(), "combat acceptance requires an existing war");
        for (const auto conflict : wars)
            for (const auto attacker : Related(conflict, "dillen.war.attacker"))
                for (const auto defender : Related(conflict, "dillen.war.defender"))
                {
                    if (attacker == defender) continue;
                    if (auto match = Engage(world, attacker, defender)) return std::move(*match);
                    if (auto match = Engage(world, defender, attacker)) return std::move(*match);
                }
        throw std::runtime_error("no eligible opposing divisions, commander and battlefield in current wars");
    }
};

}

namespace dillen::tests {

inline bool CheckAssemblyCombat(host::StandaloneSession& session, const presentation::GuiAssetCatalog& guiAssets,
    const presentation::LocalisationCsvCatalog& localisation)
{
    auto& engine = session.Runtime();
    const persistence::RuntimePersistenceService storage;
    std::vector<std::uint8_t> opening;
    if (!storage.Save(engine, opening))
    {
        std::cerr << "ASSEMBLY_COMBAT_FAILED opening save" << std::endl;
        return false;
    }
    bool passed = false;
    try
    {
        kernel::AlgorithmExecutionPolicy policy;
        for (const auto& asset : session.PresentationAssets())
            if (asset.kind == "desktop_view" && asset.properties.count("command_budget"))
                policy.instructionBudget = static_cast<std::uint32_t>(std::stoul(asset.properties.at("command_budget")));
        const assembly_combat::Scenario scenario{engine, policy, session, guiAssets, localisation};
        const auto sides = scenario.Run();
        assembly_combat::Require(static_cast<bool>(storage.Load(engine, opening)), "combat march opening restore");
        scenario.March(sides);
        passed = true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_COMBAT_FAILED " << error.what() << std::endl;
    }
    std::vector<std::uint8_t> restored;
    if (!storage.Load(engine, opening) || !storage.Save(engine, restored) || restored != opening)
    {
        std::cerr << "ASSEMBLY_COMBAT_RESTORE_FAILED" << std::endl;
        return false;
    }
    if (passed) std::cout << "ASSEMBLY_COMBAT land=ok commander=ok hours=2 opening=restored" << std::endl;
    return passed;
}

}
