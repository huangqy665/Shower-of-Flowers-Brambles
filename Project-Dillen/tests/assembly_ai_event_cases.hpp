#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <initializer_list>
#include <iostream>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>
#include "assembly_event_branches.hpp"
#include "assembly_scripted_war_cases.hpp"
#include "declared_session.hpp"

namespace dillen::tests::assembly_ai_event {

using Scenario = assembly_scripted_war_cases::Scenario;
using Entity = Scenario::Entity;
using Value = Scenario::Value;
using Save = Scenario::Save;
using Countries = std::map<std::string, Entity>;
using Status = runtime::SemanticTransactionStatus;
using Outcome = kernel::AlgorithmSemanticPredicateOutcome;

struct Cases
{
    const Countries& countries;
    Scenario state;
    assembly_interaction::EventBranches events;

    static constexpr auto answer = "dillen.events.policy::answer";
    static constexpr auto incident = "dillen.events::1000027";
    static constexpr auto surrender = "dillen.events::1000141";
    static constexpr auto owns = "dillen.country.owns_region";
    static constexpr auto camp = "dillen.country.in_faction";
    static constexpr auto politics = "dillen.country.political_values";

    static void Require(bool passed, const std::string& message)
    {
        Scenario::Require(passed, "AI event " + message);
    }

    std::uint64_t Draws(const char* name = "dillen.events.policy") const
    {
        const auto* stream = state.engine.RngSnapshot().Find(kernel::StableRngStreamId(name));
        Require(stream != nullptr, std::string("missing stream ") + name);
        return stream->drawCount;
    }

    std::uint64_t Roll(std::uint64_t offset) const
    {
        const auto stream = kernel::StableRngStreamId("dillen.events.policy");
        const auto raw = state.engine.RngSnapshot().Preview(stream, offset);
        Require(raw >= (std::uint64_t{0} - 100) % 100, "unexpected rejection draw");
        return raw % 100;
    }

    void Answer(std::uint64_t expectedDraws) const
    {
        const auto before = Draws(), decisions = Draws("dillen.ai.decisions");
        state.Apply(answer, state.world, {});
        Require(Draws() == before + expectedDraws && Draws("dillen.ai.decisions") == decisions,
            "answer draw count: expected " + std::to_string(expectedDraws) + " got " + std::to_string(Draws() - before));
    }

    void Options(const char* name, std::initializer_list<std::pair<const char*, double>> expected) const
    {
        const auto program = kernel::StableContextProgramId(name);
        const auto* compiled = state.engine.Catalog().FindContextProgram(program);
        Require(compiled && compiled->admitOnSchedule, std::string(name) + " not admitted on schedule");
        const auto& data = std::get<Value::Object>(compiled->metadata.data);
        const auto& options = std::get<Value::List>(data.at("options").data);
        Require(options.size() == expected.size(), std::string(name) + " wrong option count");
        std::size_t index = 0;
        for (const auto& [key, factor] : expected)
        {
            const auto& option = std::get<Value::Object>(options.at(index++).data);
            const auto entry = kernel::StableContextEntryId(program, key);
            Require(option.at("entry") == Value(key) && option.at("factor") == Value(factor)
                && std::any_of(compiled->entries.begin(), compiled->entries.end(), [&](const auto& item) {
                    return item.id == entry && item.transaction.resolved;
                }), std::string(name) + " missing or misweighted " + key);
        }
    }

    void Modifiers(const runtime::PendingContextCall& call, std::size_t optionIndex,
        std::initializer_list<std::pair<double, bool>> expected) const
    {
        const auto* compiled = state.engine.Catalog().FindContextProgram(call.program);
        Require(compiled != nullptr, "missing ballot program");
        const auto& data = std::get<Value::Object>(compiled->metadata.data);
        const auto& options = std::get<Value::List>(data.at("options").data);
        const auto& option = std::get<Value::Object>(options.at(optionIndex).data);
        const auto& modifiers = std::get<Value::List>(option.at("modifiers").data);
        Require(modifiers.size() == expected.size(), "wrong modifier count");
        std::size_t index = 0;
        for (const auto& [factor, matches] : expected)
        {
            const auto& rule = std::get<Value::Object>(modifiers.at(index++).data);
            const auto& name = std::get<std::string>(rule.at("predicate").data);
            const auto predicate = kernel::StableContextPredicateId(call.program, name);
            const auto result = state.engine.QueryContextPredicate(call.program, predicate, call.arguments, events.policy);
            Require(rule.at("factor") == Value(factor) && result.outcome == (matches ? Outcome::Match : Outcome::NoMatch),
                name + " wrong modifier in pending scope: " + result.message);
        }
    }

    void Produce(const char* name, Entity actor, const char* choice = nullptr, Entity source = {}) const
    {
        const auto program = kernel::StableContextProgramId(name);
        auto args = events.Arguments(program, actor);
        if (source.value)
        {
            const auto& roles = state.engine.Catalog().FindContextProgram(program)->subject.roles;
            const auto role = std::find_if(roles.begin(), roles.end(),
                [](const auto& item) { return item.schema.name == "action_source"; });
            Require(role != roles.end(), std::string(name) + " no source role");
            args.roles.at(static_cast<std::size_t>(role - roles.begin())) = std::vector<Scenario::Ref>{state.Reference(source)};
        }
        std::optional<kernel::ContextEntryId> entry;
        if (choice) entry = kernel::StableContextEntryId(program, choice);
        const auto result = state.engine.ApplyContextProgram(program, entry, args, state.engine.Query().Tick(), state.policy);
        Require(static_cast<bool>(result), std::string(name) + " " + result.precondition.message + " " + result.effects.message);
    }

    runtime::PendingContextCall Notice(const char* name, Entity recipient, Entity source = {}) const
    {
        const auto call = state.Pending(name, recipient, source);
        Require(call && state.engine.CheckContextCall(call->sequence, events.policy).outcome == Outcome::Match,
            std::string(name) + " not pending and eligible");
        return *call;
    }

    void Consumed(const runtime::PendingContextCall& call) const
    {
        runtime::PendingContextCall leftover;
        Require(!state.engine.FindContextCall(call.sequence, leftover), "unconsumed sequence " + std::to_string(call.sequence));
    }

    void Submit(const runtime::PendingContextCall& call, const char* key, Status expected) const
    {
        const auto before = Draws();
        const auto revision = state.engine.Query().Revision();
        const auto result = state.engine.ApplyContextCall(call.sequence, kernel::StableContextEntryId(call.program, key), state.policy);
        Require(result.status == expected && Draws() == before
            && (expected == Status::Committed || state.engine.Query().Revision() == revision),
            std::string(key) + " status=" + std::to_string(static_cast<int>(result.status)) + " "
                + result.precondition.message + " " + result.effects.message);
    }

    void NoWeight() const
    {
        const auto britain = countries.at("ENG"), soviets = countries.at("SOV");
        const auto alliance = kernel::StableRelationTypeId("dillen.diplomacy.alliance");
        const kernel::WorldTransaction witness{{
            kernel::WorldCommand::AddRelation(alliance, soviets, britain),
            kernel::WorldCommand::AddRelation(alliance, britain, soviets)}};
        Require(static_cast<bool>(state.engine.ApplyImmediate(witness, state.engine.Query().Tick())), "6603 alliance fixture");
        Options("dillen.events::6603", {{"$index:0", 0}, {"$index:1", 0}});
        Produce("dillen.events::203118", britain, "$index:0");
        const auto zero = Notice("dillen.events::6603", soviets, britain);
        Answer(0);
        Consumed(zero);
        const auto peers = state.Links(soviets, "dillen.diplomacy.alliance");
        Require(std::find(peers.begin(), peers.end(), britain) != peers.end(), "zero weights selected the second effect");
    }

    void SameTick() const
    {
        const auto germany = countries.at("GER"), poland = countries.at("POL"), britain = countries.at("ENG");
        const auto soviets = countries.at("SOV"), czechs = countries.at("CZE");
        const auto capitals = state.Links(poland, "dillen.country.capital_region");
        Require(capitals.size() == 1 && state.Links(poland, camp).empty(), "expected non-aligned Poland");
        const auto capital = capitals.front();
        Options(surrender, {{"exile", 50}, {"annex", 50}});
        Options("dillen.events::1204", {{"$index:0", 1}, {"$index:1", 1}});
        Options("dillen.events::1504", {{"$index:0", 100}, {"$index:1", 1}});
        Produce("dillen.events::1501", soviets, "$index:2", germany);
        Produce("dillen.events::1201", czechs, "$index:2", britain);
        const auto pact = Notice("dillen.events::1504", germany, soviets);
        const auto munich = Notice("dillen.events::1204", germany, czechs);
        const auto dissent = state.Field<double>(germany, "dillen.country.sentiment", "dissent");
        Produce("dillen.decisions::introduction_chc", countries.at("CHC"));
        Produce("dillen.decisions::introduction_chi", countries.at("CHI"));
        const auto first = Notice("dillen.events::1000001", countries.at("CHC"), countries.at("CHC"));
        const auto second = Notice("dillen.events::1000002", countries.at("CHI"), countries.at("CHI"));
        Produce("dillen.events::1401", poland, "$index:0", britain);
        const auto join = Notice("dillen.events::1402", britain, poland);
        const auto vote = Roll(3);
        Require(vote > 0 && vote <= 50, "need a roll distinguishing 0:50 from 50:50");
        const auto prefix = Scenario::Checkpoint(state.engine, "before 1402");
        const auto deliver = [&] {
            state.Apply("dillen.diplomacy.completion::conquer", poland, {germany, state.world});
            const auto call = Notice(surrender, poland, germany);
            Require(call.sequence > join.sequence, "surrender must follow the alliance notice");
            return call;
        };
        const auto player = [&] {
            Require(Notice("dillen.events::1504", germany, soviets).sequence == pact.sequence
                && Notice("dillen.events::1204", germany, czechs).sequence == munich.sequence
                && state.Field<double>(germany, "dillen.country.sentiment", "dissent") == dissent,
                "changed player option or sequence");
        };
        const auto loss = deliver();
        Modifiers(loss, 0, {{1, false}, {0, true}});
        const auto pending = Scenario::Checkpoint(state.engine, "mixed pending");
        Submit(loss, "$index:0", Status::EntryMissing);
        Require(Scenario::Checkpoint(state.engine, "bad option") == pending, "unnamed alias consumed a named choice");
        Answer(4);
        for (const auto& call : {first, second, join, loss}) Consumed(call);
        Require(state.Links(capital, owns, true) == std::vector<Entity>{germany}
            && state.Links(poland, owns).empty()
            && !state.Field<bool>(poland, "dillen.country.lifecycle", "government_in_exile"),
            "1402 retroactively changed 1000141 from annex to exile");
        const auto reply = Notice("dillen.events::1000140", germany, poland);
        player();
        Answer(0);
        player();
        Submit(munich, "$index:0", Status::Committed);
        Consumed(munich);
        Submit(munich, "$index:0", Status::CallMissing);
        Require(state.Field<double>(germany, "dillen.country.sentiment", "dissent") == dissent + 5.0
            && Notice("dillen.events::1504", germany, soviets).sequence == pact.sequence,
            "answering the second player event changed the first or repeated its effect");
        Submit(reply, "acknowledge", Status::Committed);
        Consumed(reply);

        state.Reload(prefix, "before 1402");
        Answer(3);
        player();
        Require(!state.Links(poland, camp).empty() && state.Links(poland, camp) == state.Links(britain, camp)
            && Roll(0) == vote, "1402 did not change the faction before the control vote");
        const auto later = deliver();
        Modifiers(later, 0, {{1, true}, {0, false}});
        Answer(1);
        Consumed(later);
        Require(state.Field<bool>(poland, "dillen.country.lifecycle", "government_in_exile")
            && state.Links(capital, owns, true) == std::vector<Entity>{poland}
            && state.Links(capital, "dillen.country.controls_region", true) == std::vector<Entity>{germany},
            "an already allied Poland did not choose exile on the same roll");
        Notice("dillen.events::1000140", germany, poland);
        player();
    }

    void IsolateIncident(Entity actor) const
    {
        const auto component = kernel::StableComponentTypeId("dillen.country.ai");
        const auto slot = state.engine.Catalog().ResolveComponentFieldSlot(component, 1, "event_pool");
        Require(slot.has_value(), "missing event pool");
        kernel::WorldTransaction filter;
        for (const auto& country : countries)
        {
            const auto entries = state.Field<Value::List>(country.second, "dillen.country.ai", "event_pool");
            Value::List retained;
            if (country.second == actor)
                for (const auto& entry : entries)
                    if (entry == Value("1000027")) retained.push_back(entry);
            if (retained.size() != entries.size()) filter.commands.push_back(
                kernel::WorldCommand::SetComponentField(country.second, component, *slot, Value(std::move(retained))));
        }
        Require(filter.commands.empty() || state.engine.ApplyImmediate(filter, state.engine.Query().Tick()),
            "filter unrelated candidates");
    }

    std::uint64_t Xian(bool humanChc) const
    {
        const auto actor = countries.at("CDB"), china = countries.at("CHI"), communists = countries.at("CHC");
        const auto* flags = "dillen.script.flags";
        const auto original = state.Field<Value::Object>(actor, flags, "flags");
        Require(state.Field<bool>(actor, "dillen.country.control", "ai")
            && state.Field<bool>(communists, "dillen.country.control", "ai") == !humanChc
            && state.Candidate(actor, "event_pool", "1000027") && !state.Candidate(actor, "event_candidates", "1000027")
            && !state.Candidate(actor, "event_pool", "1000154"), "wrong AI ownership or opening candidates");
        Options(incident, {{"$index:0", 80}, {"$index:1", 20}});
        events.Expect(incident, actor, false);
        const auto program = kernel::StableContextProgramId(incident);
        const auto revision = state.engine.Query().Revision();
        const auto denied = state.engine.ApplyContextProgram(program, kernel::StableContextEntryId(program, "$index:1"),
            events.Arguments(program, actor), state.engine.Query().Tick(), state.policy);
        Require(denied.status == Status::PreconditionRejected && denied.precondition.outcome == Outcome::NoMatch
            && state.engine.Query().Revision() == revision, "unqualified 1000027 committed");
        IsolateIncident(actor);
        events.Flags(actor, {"Xaction_CDB"});
        state.Apply("dillen.events.policy::monthly", state.world, {});
        Require(state.Candidate(actor, "event_candidates", "1000027"), "monthly did not admit 1000027");
        events.Set(actor, flags, "flags", Value(original));
        const auto before = Draws();
        state.Apply("dillen.events.policy::daily", state.world, {});
        Require(!state.Pending(incident, actor) && Draws() == before + 1, "daily skipped trigger recheck");
        events.Flags(actor, {"Xaction_CDB"});
        events.Expect(incident, actor, true);
        state.Apply("dillen.events.policy::daily", state.world, {});
        events.Set(actor, flags, "flags", Value(original));
        events.Expect(incident, actor, false);
        const auto call = Notice(incident, actor);
        Modifiers(call, 1, {{0, humanChc}, {1, !humanChc}});
        const auto vote = Roll(0);
        Require(Draws() == before + 3 && vote > 80, "need upper interval of the original 80:20 vote");
        const auto unity = [&] {
            return std::get<double>(state.Field<Value::Object>(china, politics, "values").at("national_unity").data);
        };
        const auto initial = unity();
        const auto pending = Scenario::Checkpoint(state.engine, "Xian ballot");
        const auto resolve = [&] {
            Require(Notice(incident, actor).sequence == call.sequence && Roll(0) == vote, "Xian ballot changed");
            Answer(1);
            Consumed(call);
            Require(state.Flag(state.world, "Event10000271") == humanChc
                && state.Flag(state.world, "Event10000272") == !humanChc
                && (humanChc ? unity() == initial : unity() < initial), "Xian country modifier or selected effect mismatch");
        };
        resolve();
        const auto resolved = Scenario::Checkpoint(state.engine, "Xian resolved");
        state.Reload(pending, "Xian ballot");
        resolve();
        Require(Scenario::Checkpoint(state.engine, "Xian replay") == resolved, "Xian replay diverged");
        if (humanChc)
        {
            const auto human = Notice("dillen.events::1000152", communists, actor);
            const auto news = Notice("dillen.events::1000153", china, actor);
            const auto next = Notice("dillen.events::1000154", actor, actor);
            Answer(2);
            Consumed(news);
            Consumed(next);
            Notice("dillen.events::1000155", actor, actor);
            Require(Notice("dillen.events::1000152", communists, actor).sequence == human.sequence,
                "CHC notification was auto-answered");
        }
        else
        {
            Notice("dillen.events::1000156", actor, actor);
            state.Reload(pending, "Xian negative control");
            auto values = state.Field<Value::Object>(china, politics, "values");
            Require(values.erase("national_unity") == 1, "missing unity before negative control");
            events.Set(china, politics, "values", Value(std::move(values)));
            const auto incomplete = Scenario::Checkpoint(state.engine, "missing unity");
            const auto failed = state.engine.ApplyContextProgram(kernel::StableContextProgramId(answer), std::nullopt,
                state.Arguments(state.world, {}), state.engine.Query().Tick(), state.policy);
            Require(failed.status == Status::EffectsRejected && Scenario::Checkpoint(state.engine, "failed vote") == incomplete
                && Notice(incident, actor).sequence == call.sequence && Roll(0) == vote,
                "failed option leaked a draw, cancellation or partial effects: " + failed.effects.message);
        }
        return vote;
    }
};

inline bool Check(host::StandaloneSession& session, const Countries& countries, std::uint64_t worldId,
    const kernel::AlgorithmExecutionPolicy& policy, const kernel::AlgorithmExecutionPolicy& commandPolicy, const Save& opening)
{
    const char* stage = "initialize";
    try
    {
        world::AuthoritativeWorld branch;
        runtime::KernelRuntime sandbox(branch, session.Runtime().Catalog(), runtime::WorldEventRetention::DispatchOnly);
        const Entity world{worldId};
        const Cases cases{countries, {sandbox, commandPolicy, world}, {sandbox, policy, world, countries.at("SOV")}};
        const auto& state = cases.state;
        state.Reload(opening, stage);
        state.Apply("dillen.ai.session::initialize", world, {countries.at("GER")});
        const auto german = Scenario::Checkpoint(sandbox, stage);
        stage = "zero weight";
        cases.NoWeight();
        stage = "same tick";
        state.Reload(german, stage);
        cases.SameTick();
        stage = "Xian AI";
        state.Reload(german, stage);
        const auto vote = cases.Xian(false);
        stage = "Xian CHC";
        state.Reload(opening, stage);
        state.Apply("dillen.ai.session::initialize", world, {countries.at("CHC")});
        Cases::Require(cases.Xian(true) == vote, "country comparison used different rolls");
        std::cout << "ASSEMBLY_AI_EVENT zero=first player=manual batch=annex later=exile xian_roll=" << vote
            << " modifier=ok rollback=ok replay=ok" << std::endl;
        return true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_AI_EVENT_FAILED " << stage << " " << error.what() << std::endl;
        return false;
    }
}

}
