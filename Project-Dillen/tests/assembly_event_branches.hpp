#pragma once

#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>
#include "kernel_runtime.hpp"

namespace dillen::tests::assembly_interaction {

struct EventBranches
{
    using Entity = kernel::EntityId;
    using Value = kernel::MechanismValue;
    using Ref = kernel::MechanismReference;
    using Command = kernel::WorldCommand;
    using Outcome = kernel::AlgorithmSemanticPredicateOutcome;

    runtime::KernelRuntime& engine;
    const kernel::AlgorithmExecutionPolicy& policy;
    Entity world;
    Entity soviet;

    static void Require(bool passed, const std::string& message)
    {
        if (!passed) throw std::runtime_error(message);
    }

    static Entity Country(const std::string& tag)
    {
        return kernel::StableEntityId(kernel::StableEntityDefinitionId(kernel::StableEntityTypeId("dillen.country"),
            "dillen.country." + tag));
    }

    static Entity Province(int number)
    {
        return kernel::StableEntityId(kernel::StableEntityDefinitionId(kernel::StableEntityTypeId("dillen.map.region"),
            "dillen.map.region_" + std::to_string(number)));
    }

    Ref Reference(Entity subject) const
    {
        const auto* entity = engine.Query().Entities().Find(subject);
        Require(entity != nullptr, "missing entity " + std::to_string(subject.value));
        return {kernel::MechanismReferenceKind::Entity, entity->type.value, subject.value};
    }

    template<typename Type>
    Type Field(Entity owner, const char* component, const char* name) const
    {
        const auto type = kernel::StableComponentTypeId(component);
        const auto slot = engine.Catalog().ResolveComponentFieldSlot(type, 1, name);
        const auto* value = slot ? engine.Query().Components().FindField(owner, type, *slot) : nullptr;
        const auto* result = value ? std::get_if<Type>(&value->data) : nullptr;
        Require(result != nullptr, std::string("missing field ") + component + "." + name);
        return *result;
    }

    void Set(Entity owner, const char* component, const char* name, Value value) const
    {
        const auto type = kernel::StableComponentTypeId(component);
        const auto slot = engine.Catalog().ResolveComponentFieldSlot(type, 1, name);
        Require(slot && engine.ApplyImmediate(kernel::WorldTransaction{{
            Command::SetComponentField(owner, type, *slot, std::move(value))}}, engine.Query().Tick()),
            std::string("fixture rejected: ") + component + "." + name);
    }

    void Flags(Entity owner, std::initializer_list<const char*> names) const
    {
        auto flags = Field<Value::Object>(owner, "dillen.script.flags", "flags");
        for (const auto* name : names) flags[name] = Value(true);
        Set(owner, "dillen.script.flags", "flags", Value(std::move(flags)));
    }

    void Control(int number, Entity controller) const
    {
        const auto site = Province(number);
        const auto type = kernel::StableRelationTypeId("dillen.country.controls_region");
        const auto& edges = engine.Query().Relations().Incoming(type, site);
        Require(edges.size() == 1, "expected one controller for " + std::to_string(number));
        const kernel::WorldTransaction change{{Command::RemoveRelation(edges.front()), Command::AddRelation(type, controller, site)}};
        Require(static_cast<bool>(engine.ApplyImmediate(change, engine.Query().Tick())),
            "controller fixture rejected for " + std::to_string(number));
    }

    runtime::SemanticEffectArguments Arguments(kernel::ContextProgramId program, Entity actor, Entity peer = {}) const
    {
        const auto* compiled = engine.Catalog().FindContextProgram(program);
        Require(compiled != nullptr, "missing context program " + std::to_string(program.value));
        runtime::SemanticEffectArguments args;
        args.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            Reference(actor).type, actor.value, {}};
        for (const auto& role : compiled->subject.roles)
        {
            std::vector<Ref> members;
            if (role.schema.name == "world") members.push_back(Reference(world));
            else if (role.schema.name == "action_recipient") members.push_back(Reference(actor));
            else if (role.schema.name == "recipient") members.push_back(Reference(peer));
            args.roles.emplace_back(std::move(members));
        }
        return args;
    }

    void Expect(const std::string& name, Entity actor, bool expected, const char* predicate = nullptr, Entity peer = {}) const
    {
        const auto program = kernel::StableContextProgramId(name);
        const auto args = Arguments(program, actor, peer);
        const auto result = predicate
            ? engine.QueryContextPredicate(program, kernel::StableContextPredicateId(program, predicate), args, policy)
            : engine.CheckContextProgram(program, args, policy);
        Require(result.outcome == (expected ? Outcome::Match : Outcome::NoMatch),
            name + "." + (predicate ? predicate : "eligible") + (expected ? " expected match: " : " expected denial: ") + result.message);
    }

    void Italy() const
    {
        const auto italy = Country("ita");
        const auto* decision = "dillen.decisions::Africa_first";
        for (const auto* tag : {"fra", "eng"})
            Expect("dillen.diplomacy.war_actions::pair_facts", italy, false, "at_war", Country(tag));
        auto politics = Field<Value::Object>(italy, "dillen.country.political_values", "values");
        politics["organization"] = Value(Value::Object{{"fascistic", Value(74.0)}});
        politics["popularity"] = Value(Value::Object{{"fascistic", Value(0.0)}});
        Set(italy, "dillen.country.political_values", "values", Value(std::move(politics)));
        Expect(decision, italy, false, "allow");
        Control(5484, Country("ger"));
        Expect(decision, italy, false, "allow");
        politics = Field<Value::Object>(italy, "dillen.country.political_values", "values");
        politics["organization"] = Value(Value::Object{{"fascistic", Value(75.0)}});
        Set(italy, "dillen.country.political_values", "values", Value(std::move(politics)));
        Expect(decision, italy, true, "allow");
        politics = Field<Value::Object>(italy, "dillen.country.political_values", "values");
        const auto ruling = politics.at("ruling_ideology");
        const auto german = Field<Value::Object>(Country("ger"), "dillen.country.political_values", "values");
        politics["ruling_ideology"] = german.at("ruling_ideology");
        politics["organization"] = Value(Value::Object{{"national_socialist", Value(90.0)}, {"fascistic", Value(90.0)}});
        Set(italy, "dillen.country.political_values", "values", Value(politics));
        Expect(decision, italy, false, "allow");
        politics["ruling_ideology"] = ruling;
        Set(italy, "dillen.country.political_values", "values", Value(std::move(politics)));
        Expect(decision, italy, true, "allow");
        Flags(italy, {"Itali_in_africa"});
        Expect(decision, italy, false, "allow");
        std::cout << "ASSEMBLY_DECISION ITA Africa_first ruling_ideology=checked organization_74_75=checked war_with_FRA_ENG=no\n";
    }

    void Choose(const std::string& name, Entity actor) const
    {
        const auto program = kernel::StableContextProgramId(name);
        const auto result = engine.ApplyContextProgram(program, kernel::StableContextEntryId(program, "$index:0"),
            Arguments(program, actor), engine.Query().Tick(), policy);
        Require(static_cast<bool>(result), name + " choice status=" + std::to_string(static_cast<int>(result.status))
            + " " + result.precondition.message + " " + result.effects.message);
    }

    void Notify(const std::string& parent, const std::string& child, Entity recipient, const char* choice) const
    {
        const auto target = kernel::StableContextProgramId(child);
        const auto before = engine.PendingContextCalls();
        Choose(parent, soviet);
        const auto calls = engine.PendingContextCalls();
        const auto fresh = [&](const auto& call) {
            return call.program == target && std::none_of(before.begin(), before.end(),
                [&](const auto& old) { return old.sequence == call.sequence; });
        };
        const auto call = std::find_if(calls.begin(), calls.end(), fresh);
        Require(call != calls.end() && std::count_if(calls.begin(), calls.end(), fresh) == 1 && call->admitted
            && call->dueTick == engine.Query().Tick() && call->arguments.subject
            && call->arguments.subject->kind == kernel::AlgorithmSemanticScopeSubjectKind::Entity
            && call->arguments.subject->type == Reference(recipient).type && call->arguments.subject->id == recipient.value,
            parent + " did not admit exactly one " + child + " for the correct country");
        const auto& roles = engine.Catalog().FindContextProgram(target)->subject.roles;
        Require(roles.size() == call->arguments.roles.size(), child + " role count mismatch");
        for (const auto* name : {"action_source", "action_recipient", "world"})
        {
            const auto role = std::find_if(roles.begin(), roles.end(), [&](const auto& item) { return item.schema.name == name; });
            Require(role != roles.end(), child + " missing role " + name);
            const auto& values = call->arguments.roles[static_cast<std::size_t>(role - roles.begin())];
            const auto owner = role->schema.name == "world" ? world : role->schema.name == "action_source" ? soviet : recipient;
            Require(values && values->size() == 1 && values->front() == Reference(owner), child + " incorrect " + name);
        }
        const auto answered = engine.ApplyContextCall(call->sequence, kernel::StableContextEntryId(target, choice), policy);
        runtime::PendingContextCall remaining;
        Require(answered && !engine.FindContextCall(call->sequence, remaining),
            child + " answer status=" + std::to_string(static_cast<int>(answered.status))
                + " " + answered.precondition.message + " " + answered.effects.message);
    }

    void Ultimatums() const
    {
        const auto finland = Country("fin"), romania = Country("rom");
        const auto provinceType = kernel::StableEntityTypeId("dillen.map.region");
        for (const auto* name : {"dillen.events::6501", "dillen.events::6502"})
        {
            const auto* original = engine.Catalog().FindContextProgram(kernel::StableContextProgramId(name));
            Require(original && original->subject.referenceType == provinceType.value, std::string(name) + " lost its province subject");
        }
        const auto territory = [&](int number, Entity initial, bool transferred, Entity controller = {}) {
            const auto linked = [&](const char* relation, Entity owner) {
                const auto type = kernel::StableRelationTypeId(relation);
                return engine.Query().Relations().Find(kernel::StableRelationId(type, owner, Province(number))) != nullptr;
            };
            const auto holder = transferred ? soviet : initial;
            Require(linked("dillen.country.owns_region", holder)
                && linked("dillen.country.controls_region", controller.value ? controller : holder)
                && linked("dillen.country.core_on_region", initial) == !transferred,
                "unexpected ownership, control or core at " + std::to_string(number));
        };
        Flags(world, {"Xaction_East_eroup_gizui3"});
        Expect("dillen.events::203121", soviet, false);
        Set(Country("pol"), "dillen.country.lifecycle", "government_in_exile", Value(true));
        territory(656, finland, false);
        Notify("dillen.events::203121", "dillen.events::65012", finland, "$index:1");
        territory(656, finland, true);
        Require(Field<Value::Object>(world, "dillen.script.flags", "flags").count("FIN_lost1") == 1, "65012 missing FIN_lost1");
        Expect("dillen.events::2031213", soviet, false);
        for (const int number : {1178, 906, 1442}) Control(number, soviet);
        for (const int number : {3240, 3307, 3513}) territory(number, romania, false);
        Control(3173, finland);
        territory(3173, romania, false, finland);
        Notify("dillen.events::2031213", "dillen.events::65022", romania, "$index:1");
        for (const int number : {3240, 3307, 3513}) territory(number, romania, true);
        territory(3173, romania, false, finland);
        std::cout << "ASSEMBLY_EVENT SOV->FIN/ROM 65012 65022 transferred=656,3240,3307,3513 excluded=3173\n";
    }

    void Japan() const
    {
        const auto japan = Country("jap");
        Flags(world, {"Event80", "Yaert", "GER_Lost"});
        auto politics = Field<Value::Object>(japan, "dillen.country.political_values", "values");
        auto inputs = Field<Value::Object>(japan, "dillen.country.strategic", "inputs");
        politics["national_unity"] = Value(100.0);
        inputs["national_unity_effect_raw"] = Value(std::int64_t{0});
        Set(japan, "dillen.country.political_values", "values", Value(std::move(politics)));
        Set(japan, "dillen.country.strategic", "inputs", Value(std::move(inputs)));
        const auto dissent = Field<double>(japan, "dillen.country.sentiment", "dissent");
        Notify("dillen.events::80017", "dillen.events::800018", japan, "$index:0");
        Require(Field<Value::Object>(japan, "dillen.country.political_values", "values").at("national_unity") == Value(5.0)
            && Field<double>(japan, "dillen.country.sentiment", "dissent") == dissent + 30.0, "800018 wrong JAP effects");
        std::cout << "ASSEMBLY_EVENT 80017 SOV->JAP 800018 unity=100->5 dissent=+30\n";
    }

    void OpeningIntroductions() const
    {
        const auto introduce = [&](const char* tag, const char* decision, const char* event) {
            const auto actor = Country(tag);
            const auto program = kernel::StableContextProgramId(decision);
            const auto target = kernel::StableContextProgramId(event);
            Expect(decision, actor, true, "potential");
            const auto result = engine.ApplyContextProgram(program, std::nullopt, Arguments(program, actor),
                engine.Query().Tick(), policy);
            Require(static_cast<bool>(result), std::string(decision) + " failed: " + result.precondition.message + result.effects.message);
            const auto calls = engine.PendingContextCalls();
            const auto match = [&](const auto& call) { return call.program == target; };
            const auto found = std::find_if(calls.begin(), calls.end(), match);
            Require(found != calls.end() && std::count_if(calls.begin(), calls.end(), match) == 1 && found->admitted
                && found->arguments.subject && found->arguments.subject->id == actor.value,
                std::string(decision) + " did not schedule its introduction");
            const auto answer = engine.ApplyContextCall(found->sequence, kernel::StableContextEntryId(target, "acknowledge"), policy);
            Require(static_cast<bool>(answer), std::string(event) + " acknowledgement: " + answer.effects.message);
            Expect(decision, actor, false, "potential");
        };
        Expect("dillen.decisions::introduction_chcw", Country("chc"), false, "potential");
        Set(world, "dillen.world.clock", "origin_units", Value(std::int64_t{1945 * 365 * 24}));
        Set(world, "dillen.world.clock", "origin_tick", Value(static_cast<std::int64_t>(engine.Query().Tick())));
        introduce("chc", "dillen.decisions::introduction_chcw", "dillen.events::10000052");
        introduce("chi", "dillen.decisions::introduction_chiw", "dillen.events::10000062");
        std::cout << "ASSEMBLY_EVENT_INTRODUCTIONS controlled_date=1946 CHC=answered CHI=answered repeat=blocked" << std::endl;
    }

    void MassProduction() const
    {
        const auto china = Country("chc");
        const auto* grant = "dillen.events::290000";
        const auto* replacement = "dillen.events::290003";
        const auto* famine = "Event290000_modifier";
        constexpr std::int64_t january = (1941 - 1) * 365 * 24;
        Expect(grant, china, false);
        Set(world, "dillen.world.clock", "origin_units", Value(january));
        Set(world, "dillen.world.clock", "origin_tick", Value(static_cast<std::int64_t>(engine.Query().Tick())));
        Flags(china, {"Event289997", "Event201907052"});
        Expect(replacement, china, false);
        const auto timed = [&] { return Field<Value::Object>(china, "dillen.country.modifiers", "timed"); };
        const auto check = [&](const char* key, int days) {
            const auto modifiers = timed();
            Require(modifiers.count(key) == 1, std::string("missing CHC modifier ") + key);
            const auto& record = std::get<Value::Object>(modifiers.at(key).data);
            const auto definition = std::get<Ref>(record.at("definition").data);
            Require(record.at("expires_units") == Value(january + days * 24)
                && definition.kind == kernel::MechanismReferenceKind::StaticDefinition
                && definition.type == kernel::StableStaticDefinitionTypeId("dillen.event_modifier.definition").value,
                std::string("wrong expiry or definition type: ") + key);
            const kernel::StaticDefinitionId id{definition.value};
            const auto field = [&](const char* name, const Value& expected) {
                const auto slot = engine.Catalog().ResolveStaticDefinitionFieldSlot(id, name);
                const auto* actual = slot ? engine.Catalog().FindStaticDefinitionValue(id, *slot) : nullptr;
                Require(actual && *actual == expected, std::string(key) + " wrong " + name);
            };
            field("source_key", Value(key));
            if (std::string_view(key) == famine)
            {
                field("global_supplies", Value(-0.1));
                field("national_unity_effect", Value(0.01));
                field("peace_consumer_goods_demand", Value(0.05));
                field("war_consumer_goods_demand", Value(0.05));
                field("global_manpower_modifier", Value(-0.1));
                field("global_leadership_modifier", Value(-0.1));
            }
        };
        Choose(grant, china);
        check(famine, 1095);
        Expect(replacement, china, true);
        Choose(replacement, china);
        Require(!timed().count(famine), "290003 retained Event290000_modifier");
        check("Event290003_modifier", 1460);
        std::cout << "ASSEMBLY_EVENT CHC 290000->290003 timed_days=1095->1460 famine_removed=yes\n";
    }
};

}
