#pragma once

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <map>
#include <string>
#include <utility>
#include <variant>
#include <vector>
#include "algorithm_execution_budget.hpp"
#include "assembly_service_movement_acceptance.hpp"
#include "assembly_theatre_rebuild_cases.hpp"
#include "authoritative_world.hpp"
#include "frozen_runtime_catalog.hpp"
#include "mechanism_ids.hpp"
#include "runtime_persistence.hpp"

namespace dillen::tests::assembly_ai_plan_stance {

using assembly_service::Entity;
using assembly_service::Integer;
using assembly_service::Require;
using assembly_service::Scenario;
using assembly_service::Value;
using assembly_theatre_rebuild::Member;
using assembly_theatre_rebuild::Probe;
using Object = Value::Object;
using List = Value::List;
using Countries = std::map<std::string, Entity>;

inline void Policy(const kernel::FrozenRuntimeCatalog& catalog)
{
    const auto* definition = catalog.FindDefinition(kernel::StableMechanismDefinitionId(
        kernel::StableMechanismTypeId("dillen.ai.scheduler"), "dillen.ai.default"));
    Require(definition && definition->algorithm == kernel::StableAlgorithmId("dillen.ai.tick"), "missing AI tick");
    const auto* algorithm = catalog.FindAlgorithm(definition->algorithm, definition->algorithmVersion);
    const auto* scripts = catalog.Scripts();
    Require(algorithm && scripts, "missing AI policy or prepared scripts");
    const auto call = [&](const char* entry, Object input,
        kernel::MechanismValueKind kind = kernel::MechanismValueKind::Object) {
        runtime::AlgorithmExecutionBudget budget(algorithm->executionPolicy);
        const auto charge = [&](std::size_t work) {
            return work <= UINT32_MAX && budget.Consume(static_cast<std::uint32_t>(work));
        };
        Value result;
        std::string message;
        const bool ok = scripts->Invoke(entry, Value(std::move(input)), kind, charge, result, message);
        Require(ok, std::string(entry) + ": " + message);
        return result;
    };
    const auto number = [](Integer value) { return Value(value); };
    const auto head = [&](const char* id, Integer order, Integer ours, Integer theirs, List enemies) {
        return Object{{"id", Value(id)}, {"order", number(order)}, {"locations", number(1)}, {"settled", Value(false)},
            {"stance", number(1)}, {"air", number(2)}, {"naval", number(2)}, {"known", Value(true)},
            {"frontier", Value(true)}, {"coverage", number(1000)}, {"area", number(1)}, {"ours", number(ours)},
            {"theirs", number(theirs)}, {"enemies", Value(std::move(enemies))}};
    };
    const auto review = [&](List heads, Integer hour = 0, Integer offset = 0) {
        return std::get<Object>(call("ai_plan_stance_review", {{"heads", Value(std::move(heads))},
            {"hour", number(hour)}, {"offset", number(offset)}, {"tag", Value("AAA")}, {"undeclared", Value(List{})},
            {"attackers", Value(List{Value("BBB")})}, {"defenders", Value(List{Value("CCC")})}}).data);
    };
    const auto orders = [&](const Object& report, List strength = {}) {
        return std::get<Object>(call("ai_plan_stance_update", {{"review", Value(report)},
            {"strength", Value(std::move(strength))}}).data);
    };
    const auto stance = [&](const Object& result, const char* id) { return Member<Integer>(Member<Object>(result, id), "stance"); };
    auto plain = head("test", 1, 0, 0, {});
    for (const auto& [power, desired] : std::map<Integer, Integer>{{989, 2}, {990, 3}, {1979, 3}, {1980, 4}})
    {
        auto sample = head("test", 1, power, 1000, {});
        Require(stance(orders(review({Value(sample)})), "test") == desired, "thousandth threshold " + std::to_string(power));
    }
    plain["coverage"] = number(99);
    Require(stance(orders(review({Value(plain)})), "test") == 3, "no enemy ratio");
    plain["settled"] = Value(true);
    Require(orders(review({Value(plain)}, 16, 0)).empty() && orders(review({Value(plain)}, 23, 7)).empty(),
        "settled pass ran early");
    Require(stance(orders(review({Value(plain)}, 17, 0)), "test") == 3
        && stance(orders(review({Value(plain)}, 0, 7)), "test") == 3, "forced hour or wrap");
    plain["locations"] = number(0);
    Require(orders(review({Value(head("valid", 1, 0, 0, {})), Value(plain)})).empty(), "unbound agent allowed partial post");
    auto empty = head("empty", 1, 2000, 1000, {});
    empty["area"] = number(0);
    empty["naval"] = number(0);
    const auto repair = orders(review({Value(empty)}));
    Require(stance(repair, "empty") == 5 && !Member<bool>(Member<Object>(repair, "empty"), "settle")
        && Member<Integer>(Member<Object>(repair, "empty"), "air_stance") == 3
        && Member<Integer>(Member<Object>(repair, "empty"), "naval_stance") == 2, "empty hot area or service-only repair");
    empty["area"] = number(1);
    empty["naval"] = number(2);
    empty["coverage"] = number(-1);
    Require(orders(review({Value(empty)})).empty(), "missing coverage invented a stance");
    const auto west = head("west", 1, 1980, 1000, {Value("BBB"), Value("BBB"), Value("DDD")});
    const auto east = head("east", 2, 1980, 1000, {Value("CCC")});
    const auto report = review({Value(east), Value(west)});
    const auto& survey = std::get<Object>(Member<List>(report, "survey").at(0).data);
    const auto neighbours = [&](const char* tag, Integer position) {
        return Value(Object{{"tag", Value(tag)}, {"position", number(position)}});
    };
    const List adjacent{Value(List{neighbours("AAA", 1)}), Value(List{neighbours("EEE", 0)}),
        Value(List{neighbours("AAA", 1)}), Value(List{neighbours("BBB", 2)})};
    auto alignment = survey;
    alignment["tag"] = Value("AAA");
    alignment["friends"] = Value(List{Value(List{Value("EEE"), Value("FFF")})});
    alignment["together"] = Value(List{Value(List{Value("BBB")})});
    alignment["borders"] = Value(List{Value(Object{{"tag", Value("CCC")}, {"adjacent", Value(adjacent)}}),
        Value(Object{{"tag", Value("BBB")}, {"adjacent", Value(adjacent)}})});
    const auto sides = call("ai_plan_stance_sides", std::move(alignment));
    const auto& fields = std::get<Object>(sides.data);
    Require(Member<Object>(fields, "friends") == Object{{"EEE", number(1)}, {"AAA", number(2)}}
        && Member<Object>(fields, "enemies") == Object{{"BBB", number(1)}, {"DDD", number(2)}, {"CCC", number(3)}},
        "controller neighbours, common war, unique hot fronts or registry order");
    const auto weigh = [&](Integer home) {
        const Object values{{"AAA", Value(List{number(home)})}, {"EEE", Value(List{number(100)})},
            {"BBB", Value(List{number(300)})}, {"CCC", Value(List{number(300)})},
            {"DDD", Value(List{number(150), number(250)})}};
        return orders(report, {Value(Object{{"sides", sides}, {"values", Value(values)}})});
    };
    const auto equal = weigh(800), weak = weigh(799);
    Require(stance(equal, "west") == 4 && stance(equal, "east") == 3, "least tie, multi-enemy halving or 0.9 boundary");
    Require(stance(weak, "west") == 3 && stance(weak, "east") == 2, "outweighed did not drop exactly one");
    Require(weigh(-1).empty(), "missing combat value substituted");
    const auto batches = call("ai_plan_stance_batches", {{"parts", number(513)}, {"lent", Value(List{number(2)})},
        {"waiting", Value(List{number(1)})}}, kernel::MechanismValueKind::List);
    const auto span = [&](Integer first, Integer limit) {
        return Value(Object{{"first", number(first)}, {"limit", number(limit)}});
    };
    Require(batches == Value(List{Value(Object{{"parts", span(0, 512)}}),
        Value(Object{{"parts", span(512, 513)}, {"lent", span(0, 1)}, {"waiting", span(0, 1)}})}),
        "country force slices overlap or omit a formation");
    const auto part = [](const char* key) {
        return Value(Object{{"designs", Value(List{Value(key)})}, {"known", Value(true)}, {"levels", Value(Object{})}});
    };
    const Object land{{"soft_attack", number(1)}, {"hard_attack", number(1)}, {"ap_attack", number(0)},
        {"defensiveness", number(5)}, {"toughness", number(5)}, {"armor_value", number(0)}, {"softness", number(1)}};
    const Object air{{"branch", Value("air")}, {"air_attack", number(1)}, {"air_defence", number(2)}};
    const Object ship{{"branch", Value("naval")}, {"sea_attack", number(2)}, {"sea_defence", number(3)}, {"hull", number(2)}};
    const auto total = call("ai_plan_stance_value", {{"types", Value(Object{{"land", Value(land)}})},
        {"other", Value(Object{{"wing", Value(air)}, {"ship", Value(ship)}})}, {"technologies", Value(Object{})},
        {"parts", Value(List{part("land")})}, {"lent", Value(List{Value(List{part("wing")})})},
        {"waiting", Value(List{Value(List{part("ship")})})}}, kernel::MechanismValueKind::Integer);
    Require(total == number(17500), "combat value must not scale by current strength or organisation");
}

inline bool Check(host::StandaloneSession& session, const Countries& countries, std::uint64_t worldId,
    const kernel::AlgorithmExecutionPolicy& policy, const kernel::AlgorithmExecutionPolicy& commandPolicy,
    const std::vector<std::uint8_t>& opening)
{
    std::string stage = "controlled policy";
    try
    {
        Policy(session.Runtime().Catalog());
        stage = "1936 opening";
        const auto revision = session.Runtime().Query().Revision();
        world::AuthoritativeWorld branch;
        runtime::KernelRuntime sandbox(branch, session.Runtime().Catalog(), runtime::WorldEventRetention::DispatchOnly);
        const Scenario state{sandbox, policy, commandPolicy};
        const Entity world{worldId};
        const Probe probe{session, sandbox, world, policy, commandPolicy};
        const persistence::RuntimePersistenceService storage;
        const auto loaded = storage.Load(sandbox, opening);
        Require(static_cast<bool>(loaded), "load " + loaded.message);
        const auto actor = countries.at("GER"), player = countries.at("CSD");
        const auto head = probe.Read(actor).headquarters.at(1861);
        const auto protectedHead = probe.Read(player).headquarters.at(5275);
        const auto update = [&](Entity country) { return probe.Apply("dillen.ai.stances::update", country, {world}); };
        const auto put = [&](Entity entity, const char* type, const char* field, Value value) {
            const auto component = kernel::StableComponentTypeId(type);
            const auto slot = sandbox.Catalog().ResolveComponentFieldSlot(component, 1, field);
            Require(slot.has_value(), std::string(type) + "." + field);
            kernel::WorldTransaction setup;
            setup.commands.push_back(kernel::WorldCommand::SetComponentField(entity, component, *slot, std::move(value)));
            Require(static_cast<bool>(sandbox.ApplyImmediate(setup, sandbox.Query().Tick())), "fixture failed");
        };
        const auto post = [&](Entity country, Entity target, Object request) {
            auto args = state.Arguments(country, {});
            request["headquarters"] = Value(state.Reference(target));
            args.inputs["request"] = Value(std::move(request));
            state.Apply("dillen.assembly.theatre::set_plan", args);
        };
        const Object manual{{"stance", Value(Integer{4})}, {"air_stance", Value(Integer{0})}, {"naval_stance", Value(Integer{1})}};
        probe.Apply("dillen.ai.session::initialize", world, {player});
        stage = "player and control gates";
        post(player, protectedHead, manual);
        const auto protectedValues = probe.Values(protectedHead);
        Require(update(player).effects.commands.empty(), "posted player plan");
        put(player, "dillen.country.control", "ai", Value(true));
        Require(update(player).effects.commands.empty() && probe.Values(protectedHead) == protectedValues, "session player bypass");
        put(player, "dillen.country.control", "ai", Value(false));
        Require(update(actor).effects.commands.empty(), "unbound theatre activated");
        probe.Apply("dillen.ai.lua.agents::bind", actor, {world});
        probe.Apply("dillen.ai.planning::assess", actor, {world});
        const auto bound = probe.Values(head);
        put(actor, "dillen.country.control", "ai", Value(false));
        Require(update(actor).effects.commands.empty() && probe.Values(head) == bound, "manual country bypass");
        put(actor, "dillen.country.control", "ai", Value(true));
        auto delegated = bound;
        auto delegatedPlan = Member<Object>(bound, "plan");
        delegatedPlan["delegated_since"] = Value(Integer{0});
        delegated["plan"] = Value(std::move(delegatedPlan));
        put(head, "dillen.force.node", "values", Value(delegated));
        Require(update(actor).effects.commands.empty() && probe.Values(head) == delegated, "delegated plan bypass");
        put(head, "dillen.force.node", "values", Value(bound));
        stage = "historical bind and assessment";
        const auto hour = (state.Field<Integer>(world, "dillen.world.clock", "origin_units")
            + static_cast<Integer>(sandbox.Query().Tick()) - state.Field<Integer>(world, "dillen.world.clock", "origin_tick")) % 24;
        put(actor, "dillen.country.ai", "offset", Value(hour));
        auto prepared = Member<Object>(bound, "plan");
        Require(Member<Integer>(prepared, "our_power") > 0 && !Member<List>(prepared, "area").empty()
            && Member<Integer>(prepared, "air_stance") == 2 && Member<Integer>(prepared, "naval_stance") == 2,
            "missing real assessment, area or bind defaults");
        prepared["stance"] = Value(Integer{1});
        update(actor);
        Require(Member<Object>(probe.Values(head), "plan") == prepared
            && probe.Values(head).at("plan_assessment") == bound.at("plan_assessment")
            && update(actor).effects.commands.empty(), "peace preparation, field preservation or repeated write");
        stage = "settled, forced and held-back";
        post(actor, head, manual);
        Require(update(actor).effects.commands.empty(), "non-forced settled pass rewrote plan");
        post(actor, head, {{"stance", Value(Integer{2})}, {"their_power", Value(Integer{0})}});
        auto values = probe.Values(head);
        values["agent_commitment"] = Value(Object{{"frontier_at_war", Value(true)}, {"coverage", Value(Integer{198})},
            {"ready", Value(true)}, {"held", Value(Object{{"reserve", Value(true)}})}});
        auto district = Member<Object>(values, "theatre_partition");
        district["fronts"] = Value(List{Value(Object{{"enemy", Value(probe.Ref(countries.at("JAP")))}, {"hot", Value(true)}})});
        values["theatre_partition"] = Value(std::move(district));
        auto plan = Member<Object>(values, "plan");
        put(head, "dillen.force.node", "values", Value(std::move(values)));
        put(actor, "dillen.country.ai", "offset", Value((hour + 7) % 24));
        update(actor);
        const auto& after = probe.Values(head);
        const auto& line = Member<Object>(after, "agent_commitment");
        const auto actual = Member<Integer>(Member<Object>(after, "plan"), "stance");
        Require(actual == 3 || actual == 4, "hot stance missing");
        plan["stance"] = Value(actual);
        plan["air_stance"] = Value(Integer{2});
        plan["naval_stance"] = Value(Integer{2});
        Require(Member<Object>(after, "plan") == plan && !Member<bool>(line, "ready") && Member<Object>(line, "held").empty(),
            "forced post lost fields or retained reserve");
        Require(update(actor).effects.commands.empty(), "identical forced plan reposted");
        Require(probe.Values(protectedHead) == protectedValues && session.Runtime().Query().Revision() == revision,
            "modified player or original world");
        std::cout << "ASSEMBLY_AI_PLAN_STANCE hot=" << actual << std::endl;
        return true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_AI_PLAN_STANCE_FAILED " << stage << " " << error.what() << std::endl;
        return false;
    }
}

}
