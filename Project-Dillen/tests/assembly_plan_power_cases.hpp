#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <map>
#include <optional>
#include <string>
#include <variant>
#include <vector>
#include "assembly_theatre_rebuild_cases.hpp"
#include "algorithm_execution_budget.hpp"
#include "authoritative_world.hpp"
#include "runtime_persistence.hpp"
#include "static_definition_registry.hpp"

namespace dillen::tests::assembly_plan_power {

using assembly_theatre_rebuild::Entity;
using assembly_theatre_rebuild::List;
using assembly_theatre_rebuild::Member;
using assembly_theatre_rebuild::Number;
using assembly_theatre_rebuild::Object;
using assembly_theatre_rebuild::Probe;
using assembly_theatre_rebuild::Reference;
using assembly_theatre_rebuild::Require;
using assembly_theatre_rebuild::Value;

inline constexpr auto assess = "dillen.ai.planning::assess";
inline constexpr auto ai = "dillen.country.ai";
inline constexpr auto node = "dillen.force.node";

inline std::string Key(Reference reference)
{
    return std::to_string(static_cast<unsigned>(reference.kind)) + ":" + std::to_string(reference.type)
        + ":" + std::to_string(reference.value);
}

inline Number Milli(const Value& value)
{
    if (const auto* integer = std::get_if<Number>(&value.data)) return *integer * 1000;
    return std::llround(std::get<double>(value.data) * 1000.0);
}

struct Equipment
{
    const kernel::StaticDefinitionRegistry& definitions;
    std::map<std::string, const kernel::StaticDefinition*> technologies;
    Number fortLevel;

    explicit Equipment(const kernel::StaticDefinitionRegistry& registry) : definitions(registry)
    {
        const auto* fort = registry.Find(kernel::StableStaticDefinitionTypeId("dillen.building.definition"),
            "dillen.building.land_fort");
        Require(fort != nullptr, "missing land fort definition");
        fortLevel = Milli(fort->fields.at("fort_level"));
        const auto type = kernel::StableStaticDefinitionTypeId("dillen.technology.definition");
        for (const auto& entry : registry.All())
            if (entry.type == type)
                technologies.emplace(std::get<std::string>(entry.fields.at("source_key").data), &entry);
    }

    Number Power(const Probe& probe, Entity brigade) const
    {
        const auto& values = probe.Values(brigade);
        const auto* type = definitions.Resolve(Member<Reference>(values, "type"));
        Require(type && type->type == kernel::StableStaticDefinitionTypeId("dillen.unit.definition"),
            "unresolved regiment " + std::to_string(brigade.value));
        auto branch = std::get<std::string>(type->fields.at("source_key").data);
        for (auto& letter : branch)
            if (letter >= 'A' && letter <= 'Z') letter = static_cast<char>(letter - 'A' + 'a');
        std::map<std::string, Number> stats;
        for (const auto* key : {"soft_attack", "hard_attack", "ap_attack", "defensiveness", "toughness",
            "armor_value", "softness"})
            stats[key] = type->fields.count(key) ? Milli(type->fields.at(key)) : 0;
        for (const auto& part : Member<Object>(values, "technology_components"))
        {
            const auto level = std::get<Number>(part.second.data);
            if (!level) continue;
            const auto& fields = technologies.at(part.first)->fields;
            for (const auto& block : std::get<List>(fields.at(branch).data))
                for (auto& stat : stats)
                    if (const auto* bonus = std::get<Object>(block.data).get(stat.first))
                        stat.second += Milli(*bonus) * level * (stat.first == "toughness" ? 2 : 1);
        }
        const auto attack = stats.at("soft_attack") + stats.at("hard_attack") + stats.at("ap_attack");
        const auto defence = (stats.at("defensiveness") + stats.at("toughness")) / 10;
        const auto value = (attack + defence + stats.at("armor_value")) * (2000 - stats.at("softness")) / 1000;
        const auto strength = Milli(probe.Field(brigade, "dillen.force.military", "strength")) / 100;
        const auto organisation = Milli(probe.Field(brigade, "dillen.force.military", "organisation")) / 100;
        return strength * value / 1000 * organisation / 1000;
    }
};

struct Army
{
    Number power{}, brigades{}, divisions{};

    void Count(const Probe& probe, const Equipment& equipment, Entity unit, Number stance)
    {
        const bool division = probe.Field(unit, node, "kind") == Value("division");
        const auto& links = probe.engine.Query().Relations();
        Number subtotal = 0;
        for (const auto edge : links.Incoming(kernel::StableRelationTypeId("dillen.force.parent"), unit))
        {
            const auto child = links.Find(edge)->source;
            const auto& kind = probe.Field(child, node, "kind");
            if (kind == Value("regiment"))
            {
                ++brigades;
                if (division) subtotal += equipment.Power(probe, child);
            }
            else if (kind == Value("armygroup") || kind == Value("army") || kind == Value("corps")
                || kind == Value("division"))
                Count(probe, equipment, child, stance);
        }
        if (!division) return;
        ++divisions;
        const auto sites = probe.Targets(unit, "dillen.force.location");
        Require(sites.size() == 1 && probe.Field(unit, "dillen.force.movement", "status") == Value("idle"),
            "expected stationary opening division " + std::to_string(unit.value));
        const auto& damage = std::get<Object>(probe.Field(sites.front(), "dillen.map.damage", "effective_raw").data);
        const auto& levels = std::get<Object>(probe.Field(sites.front(), "dillen.map.buildings", "levels").data);
        const auto fort = damage.count("land_fort") ? Member<Number>(damage, "land_fort")
            : levels.count("land_fort") ? 1000 * Member<Number>(levels, "land_fort") : 0;
        const auto bonus = stance < 3 ? 80 * (fort * equipment.fortLevel / 1000000) : 0;
        power += subtotal * (1000 + bonus) / 1000;
    }
};

inline void SetPlan(const Probe& probe, Entity country, Entity head, Number ours, Number theirs)
{
    runtime::SemanticEffectArguments arguments;
    arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
        probe.Ref(country).type, country.value, {}};
    arguments.inputs["request"] = Value(Object{{"headquarters", Value(probe.Ref(head))},
        {"our_power", Value(ours)}, {"their_power", Value(theirs)}});
    const auto result = probe.engine.ApplyContextProgram(kernel::StableContextProgramId("dillen.assembly.theatre::set_plan"),
        std::nullopt, arguments, probe.engine.Query().Tick(), probe.commandPolicy);
    Require(result && !result.effects.commands.empty(), "set_plan: " + result.precondition.message + result.effects.message);
    const auto& plan = Member<Object>(probe.Values(head), "plan");
    Require(Member<bool>(plan, "active") && Member<Number>(plan, "our_power") == ours
        && Member<Number>(plan, "their_power") == theirs, "set_plan did not install the requested powers");
}

struct Sample
{
    Entity country, head;
    std::string label;
    Army army;
    Object plan;
    Number theirs{}, need{};

    void Verify(const Probe& probe, bool first, const Object* retained = nullptr)
    {
        const auto& land = std::get<Object>(probe.Field(country, ai, "plan_land").data);
        const auto& row = Member<Object>(Member<Object>(land, "by_head"), Key(probe.Ref(head)));
        const auto& values = probe.Values(head);
        const auto& report = Member<Object>(values, "plan_assessment");
        for (const auto* source : {&row, &report})
        {
            const auto check = [&](const char* key, Number expected) {
                const auto actual = Member<Number>(*source, key);
                Require(actual == expected, label + " " + key + " expected=" + std::to_string(expected)
                    + " actual=" + std::to_string(actual));
            };
            check("land_brigades", army.brigades);
            check("division_count", army.divisions);
            check("our_power", army.power);
        }
        if (first)
        {
            Require(Member<bool>(report, "publish"), label + " missing initial set_plan publication");
            theirs = Member<Number>(report, "their_power");
            need = Member<Number>(report, "division_need");
            Require(theirs >= 0 && need > 0, label + " invalid opposition or division need");
            plan["our_power"] = Value(army.power);
            plan["their_power"] = Value(theirs);
        }
        Require(Member<Number>(report, "their_power") == theirs && Member<Number>(report, "division_need") == need,
            label + " unstable assessment");
        Require(Member<Object>(values, "plan") == (retained ? *retained : plan),
            label + " plan writeback or unrelated plan mutation");
    }
};

inline void CheckExpeditions(const Probe& probe, const std::map<std::string, Entity>& countries)
{
    const auto actor = countries.at("JAP"), puppet = countries.at("MAN"), player = countries.at("CSD");
    constexpr auto pass = "dillen.ai.expeditions::dispatch";
    constexpr auto owns = "dillen.country.force_node";
    constexpr auto command = "dillen.force.parent";
    constexpr auto location = "dillen.force.location";
    constexpr auto supply = "dillen.supply.province";
    const auto dispatch = [&]() { probe.Apply(pass, actor, {probe.world}); };
    Require(probe.Apply(pass, player, {probe.world}).effects.commands.empty(), "player lent a unit");
    const auto under = [&](Entity country, Entity unit) {
        const auto owned = probe.Targets(country, owns);
        return std::find(owned.begin(), owned.end(), unit) != owned.end();
    };
    Entity unit{}, home{}, head{}, abroad{};
    const auto domestic = probe.Targets(actor, "dillen.country.controls_region");
    for (const auto candidate : probe.Targets(actor, owns))
    {
        if (probe.Field(candidate, node, "kind") != Value("division")
            || probe.Values(candidate).count("expeditionary_owner")) continue;
        const auto bases = probe.Targets(candidate, location);
        if (bases.size() != 1 || std::find(domestic.begin(), domestic.end(), bases.front()) == domestic.end()
            || probe.Field(bases.front(), supply, "supply_area_known") != Value(true)) continue;
        auto parent = probe.Targets(candidate, command);
        while (parent.size() == 1 && probe.Field(parent.front(), node, "kind") != Value("theatre"))
            parent = probe.Targets(parent.front(), command);
        if (parent.size() != 1 || !probe.Values(parent.front()).count("plan_assessment")) continue;
        unit = candidate;
        home = bases.front();
        head = parent.front();
        break;
    }
    for (const auto site : probe.Targets(puppet, "dillen.country.controls_region"))
        if (probe.Field(site, supply, "supply_area_known") == Value(true))
        {
            abroad = site;
            break;
        }
    Require(unit.value && abroad.value, "missing 1936 Japanese domestic or Manchurian supplied site");
    std::vector<Entity> members{unit};
    for (const auto edge : probe.engine.Query().Relations().Incoming(kernel::StableRelationTypeId(command), unit))
    {
        const auto piece = probe.engine.Query().Relations().Find(edge)->source;
        Require(probe.Field(piece, node, "kind") == Value("regiment"), "unexpected organizational child");
        members.push_back(piece);
    }
    Require(members.size() > 1, "empty test division");
    const auto put = [&](Entity target, Object data) {
        kernel::WorldTransaction edit;
        const auto type = kernel::StableComponentTypeId(node);
        const auto slot = probe.engine.Catalog().ResolveComponentFieldSlot(type, 1, "values");
        edit.commands.push_back(kernel::WorldCommand::SetComponentField(target, type, slot.value(), Value(std::move(data))));
        Require(static_cast<bool>(probe.engine.ApplyImmediate(edit, probe.engine.Query().Tick())), "expedition setup");
    };
    const auto save = [&]() {
        std::vector<std::uint8_t> bytes;
        Require(static_cast<bool>(persistence::RuntimePersistenceService{}.Save(probe.engine, bytes)), "expedition save");
        return bytes;
    };
    const auto reload = [&](const std::vector<std::uint8_t>& bytes) {
        Require(static_cast<bool>(persistence::RuntimePersistenceService{}.Load(probe.engine, bytes)), "expedition load");
    };
    const auto original = save();
    constexpr auto recall = "dillen.ai.recall::dispatch";
    constexpr auto controls = "dillen.country.controls_region";
    constexpr auto movement = "dillen.force.movement";
    const auto crossing = [&](Number from, Number to) {
        const auto start = probe.Controlled(actor, from);
        const auto end = probe.Controlled(actor, to);
        kernel::WorldTransaction relocation;
        const auto position = kernel::StableRelationTypeId(location);
        for (const auto piece : members)
        {
            const auto& prior = probe.engine.Query().Relations().Outgoing(position, piece);
            if (prior.empty()) continue;
            Require(prior.size() == 1, "formation on multiple shores");
            relocation.commands.push_back(kernel::WorldCommand::RemoveRelation(prior.front()));
            relocation.commands.push_back(kernel::WorldCommand::AddRelation(position, piece, start));
        }
        Require(static_cast<bool>(probe.engine.ApplyImmediate(relocation, probe.engine.Query().Tick())), "strait setup");
        probe.Apply("dillen.force.movement::move", unit, {actor, end});
        const auto waypoints = probe.Field(unit, movement, "route");
        const auto& legs = std::get<List>(waypoints.data);
        Require(legs.size() == 1 && Member<Reference>(std::get<Object>(legs.front().data), "province") == probe.Ref(end),
            "missing direct crossing " + std::to_string(from) + " to " + std::to_string(to));
        reload(original);
    };
    const auto superior = probe.Targets(unit, command).at(0);
    const auto regroup = [&]() {
        probe.Apply("dillen.force.commands::detach", unit, {actor, superior});
        Require(probe.Targets(unit, command).empty(), "division could not be detached");
        probe.Apply("dillen.force.theatre::assign", actor, {});
        const auto assigned = probe.Targets(unit, command);
        Require(assigned.size() == 1 && under(actor, assigned.front())
            && probe.Field(assigned.front(), node, "kind") == Value("theatre")
            && probe.Targets(unit, location) == std::vector<Entity>{home}, "theatre sort changed owner, site or failed to attach");
        return assigned.front();
    };
    const auto sorted = regroup();
    reload(original);
    Require(regroup() == sorted, "theatre sort replay differs");
    reload(original);
    std::cout << "ASSEMBLY_THEATRE_SORT JAP theatre=" << sorted.value << " station=unchanged replay=ok" << std::endl;
    constexpr auto organise = "dillen.force.theatre::reorganise";
    const auto coverage = [&](Entity country) {
        const auto snapshot = probe.Field(country, "dillen.force.theatre_state", "coverage");
        return Member<std::string>(std::get<Object>(snapshot.data), "status");
    };
    Require(coverage(player) == "ready" && probe.Apply(organise, player, {}).effects.commands.empty(),
        "player headquarters were automatically reorganised");
    const auto waiting = countries.at("GER");
    Require(coverage(waiting) == "waiting" && probe.Apply(organise, waiting, {}).effects.commands.empty(),
        "incomplete theatre assignment was consumed");
    const auto deferred = [&]() {
        Require(coverage(actor) == "ready", "lost pending theatre assignment");
        probe.Apply("dillen.force.commands::detach", unit, {actor, superior});
        probe.Apply(organise, actor, {});
        Require(coverage(actor) == "stable" && probe.Targets(unit, command) == std::vector<Entity>{sorted}
            && probe.Targets(unit, location) == std::vector<Entity>{home}, "pending theatre sort result");
        Require(probe.Apply(organise, actor, {}).effects.commands.empty(), "pending theatre sort replayed");
        probe.Apply("dillen.force.theatre::rebuild", actor, {});
        Require(coverage(actor) == "stable" && probe.Apply(organise, actor, {}).effects.commands.empty(),
            "unchanged theatre membership restarted the sort");
    };
    deferred();
    reload(original);
    deferred();
    reload(original);
    std::cout << "ASSEMBLY_THEATRE_WAITING player=kept incomplete=held assigned=once reload=ok" << std::endl;
    crossing(4746, 4798);
    crossing(4798, 4746);
    std::cout << "ASSEMBLY_STRAIT Hakodate=Mutsu bidirectional=ok" << std::endl;
    constexpr auto planRecall = "dillen.ai.recall::plan";
    const auto queued = [&]() {
        return !std::get<List>(probe.Field(actor, "dillen.country.ai", "recall_outbox").data).empty();
    };
    Require(probe.Apply(planRecall, player, {player, probe.world}).effects.commands.empty(), "recall planned for player");
    Require(probe.Apply(recall, player, {player, probe.world}).effects.commands.empty(), "recall ran for the player");
    const auto occupy = [&](Entity holder) {
        kernel::WorldTransaction changes;
        const auto control = kernel::StableRelationTypeId(controls);
        changes.commands.push_back(kernel::WorldCommand::RemoveRelation(kernel::StableRelationId(control, actor, home)));
        changes.commands.push_back(kernel::WorldCommand::AddRelation(control, holder, home));
        const auto province = kernel::StableComponentTypeId(supply);
        const auto area = probe.engine.Catalog().ResolveComponentFieldSlot(province, 1, "supply_area");
        changes.commands.push_back(kernel::WorldCommand::SetComponentField(home, province, area.value(), Value(probe.Ref(home))));
        const auto access = probe.Targets(actor, "dillen.diplomacy.military_access");
        if (std::find(access.begin(), access.end(), holder) == access.end())
            changes.commands.push_back(kernel::WorldCommand::AddRelation(
                kernel::StableRelationTypeId("dillen.diplomacy.military_access"), actor, holder));
        Require(static_cast<bool>(probe.engine.ApplyImmediate(changes, probe.engine.Query().Tick())), "recall setup");
    };
    const auto priorRoute = probe.Field(unit, movement, "route");
    occupy(puppet);
    probe.Apply(planRecall, actor, {actor, probe.world});
    probe.Apply(recall, actor, {actor, probe.world});
    Require(probe.Field(unit, movement, "route") == priorRoute, "division recalled from its own puppet");
    reload(original);
    occupy(player);
    probe.Apply(planRecall, actor, {actor, probe.world});
    Require(queued() && probe.Field(unit, movement, "route") == priorRoute, "recall bypassed the command queue");
    const auto isolated = save();
    probe.Apply(recall, actor, {actor, probe.world});
    Require(!queued(), "recall delivery did not clear the order");
    const auto returned = probe.Field(unit, movement, "route");
    const auto& route = std::get<List>(returned.data);
    Require(under(actor, unit) && !route.empty() && returned != priorRoute, "stranded division did not receive a route");
    const auto destination = Member<Reference>(std::get<Object>(route.back().data), "province");
    Require(std::any_of(domestic.begin(), domestic.end(), [&](Entity site) {
        return site != home && probe.Ref(site) == destination;
    }), "recall not routed home");
    const auto recalled = save();
    probe.Apply(planRecall, actor, {actor, probe.world});
    probe.Apply(recall, actor, {actor, probe.world});
    Require(probe.Field(unit, movement, "route") == returned, "valid return route replaced");
    reload(isolated);
    probe.Apply(recall, actor, {actor, probe.world});
    Require(save() == recalled, "recall changed across save");
    reload(original);
    std::cout << "ASSEMBLY_PLAN_RECALL actor=JAP stayed=MAN origin=" << probe.Source(home)
              << " route=" << route.size() << " protected=CSD outbox=ok replay=ok" << std::endl;
    auto values = probe.Values(unit);
    values["expeditionary_owner"] = Value("CSD");
    put(unit, values);
    dispatch();
    Require(under(actor, unit), "returned a player's loan without a recall");
    values["expeditionary_owner"] = Value("GER");
    values["land_order"] = Value(Object{{"kind", Value("strategic_redeployment")}});
    put(unit, values);
    dispatch();
    Require(under(actor, unit), "returned a formation under orders");
    values.erase("land_order");
    put(unit, values);
    dispatch();
    for (const auto member : members)
        Require(!under(actor, member) && under(countries.at("GER"), member)
            && !probe.Values(member).count("expeditionary_owner"), "return left part of a division on loan");
    Require(probe.Targets(unit, command).empty(), "returned formation retained a foreign superior");
    reload(original);
    kernel::WorldTransaction transfer;
    const auto position = kernel::StableRelationTypeId(location);
    const auto& at = probe.engine.Query().Relations().Outgoing(position, unit);
    transfer.commands.push_back(kernel::WorldCommand::RemoveRelation(at.front()));
    transfer.commands.push_back(kernel::WorldCommand::AddRelation(position, unit, abroad));
    Require(static_cast<bool>(probe.engine.ApplyImmediate(transfer, probe.engine.Query().Tick())), "expedition relocation");
    const auto area = Entity{std::get<Reference>(probe.Field(abroad, supply, "supply_area").data).value};
    auto headquarters = probe.Values(head);
    auto assessment = Member<Object>(headquarters, "plan_assessment");
    auto focus = Member<Object>(assessment, "focus");
    const auto setFocus = [&](bool covered) {
        if (covered) focus[std::to_string(probe.Source(area))] = Value(true);
        else focus.erase(std::to_string(probe.Source(area)));
        assessment["focus"] = Value(focus);
        headquarters["plan_assessment"] = Value(assessment);
        put(head, headquarters);
    };
    setFocus(true);
    dispatch();
    Require(under(actor, unit), "formation was lent inside its own focus area");
    setFocus(false);
    const auto pending = save();
    dispatch();
    for (const auto member : members)
        Require(!under(actor, member) && under(puppet, member)
            && Member<std::string>(probe.Values(member), "expeditionary_owner") == "JAP", "incomplete direct expedition");
    Require(probe.Targets(unit, command).empty() && probe.Targets(unit, location) == std::vector<Entity>{abroad},
        "lending did not sever the command chain in place");
    const auto committed = save();
    reload(pending);
    dispatch();
    Require(save() == committed, "expedition replay differs");
    reload(original);
    std::cout << "ASSEMBLY_PLAN_EXPEDITION actor=JAP holder=MAN home=" << probe.Source(home)
        << " abroad=" << probe.Source(abroad) << " pieces=" << members.size() - 1
        << " returned=GER protected=CSD busy=ok covered=ok replay=ok" << std::endl;
}

inline void SealiftPolicy(const kernel::FrozenRuntimeCatalog& catalog)
{
    const auto* definition = catalog.FindDefinition(kernel::StableMechanismDefinitionId(
        kernel::StableMechanismTypeId("dillen.ai.scheduler"), "dillen.ai.default"));
    Require(definition != nullptr, "missing AI definition");
    const auto* algorithm = catalog.FindAlgorithm(definition->algorithm, definition->algorithmVersion);
    const auto* scripts = catalog.Scripts();
    Require(algorithm && scripts, "unprepared sealift scripts");
    const auto invoke = [&](const char* entry, Value frame) {
        runtime::AlgorithmExecutionBudget budget(algorithm->executionPolicy);
        const auto charge = [&](std::size_t work) {
            return work <= UINT32_MAX && budget.Consume(static_cast<std::uint32_t>(work));
        };
        Value result;
        std::string message;
        if (!scripts->Invoke(entry, frame, kernel::MechanismValueKind::Object, charge, result, message))
            throw std::runtime_error(std::string(entry) + ": " + message);
        return std::get<Object>(std::move(result.data));
    };
    const auto number = [](Number value) { return Value(value); };
    const auto region = [&](bool away, bool enemy, bool linked, bool guarded) {
        const auto port = away ? 4798 : 4746;
        return Value(Object{{"id", number(port)}, {"ordinal", number(away ? 2 : 1)},
            {"owned", Value(!enemy)}, {"enemy", Value(enemy)}, {"need", number(away ? 1 : 0)},
            {"hot", Value(enemy)}, {"size", number(away ? 2 : 3)}, {"group", number(linked ? 4746 : port)},
            {"landing", number(enemy ? port : 0)}, {"foes", Value(List{})}, {"isolated", Value(true)},
            {"guards", Value(guarded ? Object{{"4746", number(1)}} : Object{})},
            {"ports", Value(List{Value(Object{{"id", number(port)}, {"sea", number(away ? 10560 : 10500)}})})}});
    };
    const auto plan = [&](bool sealed, bool linked, bool defended, bool fleet, bool enemy, const char* type) {
        const Value lift(Object{{"at_war", Value(true)}, {"sealed", Value(sealed)}, {"black", Value(false)},
            {"regions", Value(List{region(false, false, false, defended), region(true, enemy, linked, false)})}});
        const Value head(Object{{"key", Value("head")}, {"area", Value(List{number(4798)})},
            {"objectives", Value(List{})}, {"prior", Value(Object{})}, {"lift", lift}});
        const Value part(Object{{"maximum", number(4)}, {"strength", number(3)}, {"type", Value(type)},
            {"softness", Value(1.0)}, {"speed", number(4)}});
        const Value place(List{Value(Object{{"id", number(4746)}, {"area", number(4746)}})});
        const Value parent(List{Value("head")});
        const Value land(Object{{"key", Value("division")}, {"kind", Value("division")}, {"parents", parent},
            {"places", place}, {"route", Value(List{})}, {"available", Value(true)}, {"battles", number(0)},
            {"carriers", Value(List{})}, {"parts", Value(List{part})}, {"weight", Value(4.5)}});
        const Value headquarters(Object{{"key", Value("head")}, {"kind", Value("theatre")}, {"places", Value(List{})}});
        List units{headquarters, land};
        if (fleet)
            units.emplace_back(Object{{"key", Value("fleet")}, {"kind", Value("navy")}, {"parents", parent},
                {"places", place}, {"route", Value(List{})}, {"capacity", number(6)}});
        const auto orders = invoke("sealift_orders", Value(Object{{"heads", Value(List{head})}, {"units", Value(units)}}));
        const auto& work = Member<Object>(orders, "head");
        Object chart;
        for (const auto& request : Member<List>(work, "requests"))
        {
            const auto row = invoke("sealift_harbor", request);
            chart[Member<std::string>(row, "key")] = Value(Member<Object>(row, "value"));
        }
        return invoke("sealift_pair", Value(Object{{"work", Value(work)}, {"chart", Value(chart)}}));
    };
    const auto infantry = "infantry_brigade";
    const auto crossing = plan(false, false, false, true, false, infantry);
    Require(Member<Number>(crossing, "embark") == 4746 && Member<Number>(crossing, "debark") == 4798
        && Member<Number>(crossing, "weight") == 4 && Member<Number>(Member<Object>(crossing, "targets"), "division") == 4798,
        "shipping plan did not select the measured port pair");
    const auto waiting = plan(false, false, false, false, false, infantry);
    Require(Member<Number>(waiting, "port") == 4746 && Member<Number>(waiting, "embark") == 0
        && Member<Number>(waiting, "debark") == 0, "shipping without assigned transports");
    for (const auto& rejected : {plan(true, false, false, true, false, infantry),
                                 plan(false, true, false, true, false, infantry),
                                 plan(false, false, true, true, false, infantry),
                                 plan(false, false, false, true, true, "garrison_brigade")})
        Require(Member<Object>(rejected, "targets").empty() && Member<Number>(rejected, "weight") == 0,
            "shipping ignored blockade, region group, guard or garrison");
    std::cout << "ASSEMBLY_SEALIFT_POLICY pair=ok blocked=ok connected=ok guards=ok gather=ok" << std::endl;
}

inline bool Check(host::StandaloneSession& session, const std::map<std::string, Entity>& countries, Entity world,
    const kernel::AlgorithmExecutionPolicy& policy, const kernel::AlgorithmExecutionPolicy& commandPolicy)
{
    std::string stage = "1936.1.1";
    try
    {
        const auto& authority = session.Runtime();
        const auto revision = authority.Query().Revision();
        auto copy = authority.Query().ForkWorld(authority.RngSnapshot(), authority.Query().Tick());
        runtime::KernelRuntime engine(copy, session.Catalog(), runtime::WorldEventRetention::DispatchOnly);
        const Probe probe{session, engine, world, policy, commandPolicy};
        Require(probe.Field(world, "dillen.world.clock", "origin_units") == Value(Number{1935 * 365 * 24})
            && probe.Field(world, "dillen.world.clock", "origin_tick") == Value(static_cast<Number>(engine.Query().Tick())),
            "requires untouched opening");
        const auto player = countries.at("CSD");
        probe.Apply("dillen.ai.session::initialize", world, {player});
        Require(probe.Field(world, "dillen.ai.session", "initialized") == Value(true)
            && probe.Field(world, "dillen.ai.session", "player") == Value(probe.Ref(player))
            && probe.Field(player, "dillen.country.control", "ai") == Value(false), "CSD is not the player");
        const auto playerHead = probe.Read(player).headquarters.at(5275);
        SetPlan(probe, player, playerHead, 1234, 5678);
        const auto playerValues = probe.Values(playerHead);
        const auto playerLand = probe.Field(player, ai, "plan_land");
        const auto protectPlayer = [&] {
            Require(probe.Apply(assess, player, {world}).effects.commands.empty()
                && probe.Values(playerHead) == playerValues && probe.Field(player, ai, "plan_land") == playerLand
                && probe.Field(world, "dillen.ai.session", "player") == Value(probe.Ref(player))
                && probe.Field(player, "dillen.country.control", "ai") == Value(false), "player planning state changed");
        };
        stage = "active player guard";
        protectPlayer();
        const Equipment equipment(session.StaticDefinitions());
        std::vector<Sample> samples;
        std::map<std::string, Value> rosters;
        for (const std::string tag : {"GER", "JAP"})
        {
            stage = tag + " bind";
            const auto country = countries.at(tag);
            Require(probe.Field(country, "dillen.country.control", "ai") == Value(true), stage + " not AI");
            probe.Apply("dillen.ai.lua.agents::bind", country, {world});
            const auto heads = probe.Read(country).headquarters;
            Require(heads.size() == (tag == "GER" ? 1u : 2u), stage + " unexpected historical headquarters");
            const auto add = [&](Number seat, Number brigades, Number divisions) {
                const auto head = heads.at(seat);
                const auto& values = probe.Values(head);
                const auto& plan = Member<Object>(values, "plan");
                const auto label = tag + "/" + std::to_string(seat);
                Require(Member<bool>(plan, "active") && !values.count("plan_assessment"), label + " not freshly bound");
                Army army;
                army.Count(probe, equipment, head, plan.count("stance") ? Member<Number>(plan, "stance") : 2);
                Require(army.brigades == brigades && army.divisions == divisions && army.power >= 1000,
                    label + " unexpected historical land OOB");
                Require(!plan.count("our_power") || Member<Number>(plan, "our_power") / 1000 != army.power / 1000,
                    label + " missing initial whole-power transition");
                samples.push_back({country, head, label, army, plan});
            };
            if (tag == "GER") add(1861, 149, 42);
            else
            {
                add(5020, 151, 38);
                add(5315, 132, 42);
            }
            stage = tag + " initial assess";
            probe.Apply(assess, country, {world});
            const auto& roster = probe.Field(country, ai, "plan_land");
            Require(Member<Object>(std::get<Object>(roster.data), "by_head").size() == heads.size(),
                tag + " land projection has missing or extra headquarters");
            for (auto& sample : samples)
                if (sample.country == country) sample.Verify(probe, true);
            rosters.emplace(tag, roster);
        }
        const auto published = [&](Entity head) {
            return Member<bool>(Member<Object>(probe.Values(head), "plan_assessment"), "publish");
        };
        const auto verify = [&](bool stable) {
            for (auto& sample : samples)
            {
                sample.Verify(probe, false);
                if (stable) Require(!published(sample.head), sample.label + " duplicate set_plan publication");
            }
            for (const auto& entry : rosters)
                Require(probe.Field(countries.at(entry.first), ai, "plan_land") == entry.second, entry.first + " roster changed");
            Require(probe.Values(playerHead) == playerValues, "AI assessment changed the player's theatre");
        };
        stage = "repeat assess";
        for (const auto& entry : rosters) probe.Apply(assess, countries.at(entry.first), {world});
        verify(true);
        stage = "save assessed world";
        std::vector<std::uint8_t> saved;
        Require(static_cast<bool>(persistence::RuntimePersistenceService{}.Save(engine, saved)), "save failed");
        for (auto& sample : samples)
        {
            stage = sample.label + " whole-power boundary";
            const auto offset = [](Number power) { return power + (power % 1000 == 999 ? -1 : 1); };
            SetPlan(probe, sample.country, sample.head, offset(sample.army.power), offset(sample.theirs));
            const auto retained = Member<Object>(probe.Values(sample.head), "plan");
            probe.Apply(assess, sample.country, {world});
            Require(!published(sample.head), stage + " published sub-unit change");
            sample.Verify(probe, false, &retained);
            SetPlan(probe, sample.country, sample.head, offset(sample.army.power), sample.theirs + 1000);
            probe.Apply(assess, sample.country, {world});
            Require(published(sample.head), stage + " failed to publish opposition change");
            verify(false);
        }
        stage = "reload and reassess";
        const auto& changed = samples.front();
        SetPlan(probe, changed.country, changed.head, changed.army.power + 1000, changed.theirs);
        Require(static_cast<bool>(persistence::RuntimePersistenceService{}.Load(engine, saved)), "load failed");
        verify(true);
        for (const auto& entry : rosters) probe.Apply(assess, countries.at(entry.first), {world});
        verify(true);
        protectPlayer();
        stage = "sealift plan";
        SealiftPolicy(session.Runtime().Catalog());
        const auto lift = [&] {
            constexpr auto planLift = "dillen.ai.sealift::plan";
            Require(probe.Apply(planLift, player, {world}).effects.commands.empty(), "sealift changed manual country");
            const auto actor = countries.at("JAP");
            probe.Apply(planLift, actor, {world});
            List plans;
            std::size_t regions = 0, destinations = 0;
            for (const auto& sample : samples)
            {
                if (sample.country != actor) continue;
                const auto& values = probe.Values(sample.head);
                const auto& assessment = Member<Object>(values, "plan_assessment");
                Number regionalNeed{};
                for (const auto& region : Member<Object>(assessment, "regional_need"))
                    regionalNeed += std::get<Number>(region.second.data);
                Require(regionalNeed == Member<Number>(assessment, "division_need"), "incorrect relaxed area total");
                const auto& state = Member<Object>(Member<Object>(values, "plan_assessment"), "lift");
                const auto& orders = Member<Object>(values, "sealift_plan");
                const auto& targets = Member<Object>(orders, "targets");
                const auto embark = Member<Number>(orders, "embark");
                const auto debark = Member<Number>(orders, "debark");
                Require(embark >= 0 && debark >= 0 && ((embark > 0) == (debark > 0)), "incomplete port pair");
                Require(Member<Number>(orders, "weight") >= 0 && Member<Number>(orders, "port") >= 0,
                    "invalid sealift plan");
                if (embark > 0)
                    Require(embark != debark && !targets.empty(), "empty transport plan");
                regions += Member<List>(state, "regions").size();
                destinations += targets.size();
                plans.emplace_back(orders);
            }
            Require(plans.size() == 2 && regions > 1 && destinations > 0, "missing historical theatre targets");
            std::cout << "ASSEMBLY_SEALIFT_PLAN JAP heads=" << plans.size() << " regions=" << regions
                      << " targets=" << destinations << std::endl;
            return plans;
        };
        const auto planned = lift();
        Require(static_cast<bool>(persistence::RuntimePersistenceService{}.Load(engine, saved)), "sealift reload failed");
        Require(lift() == planned, "sealift replay differs");
        Require(static_cast<bool>(persistence::RuntimePersistenceService{}.Load(engine, saved)), "post-sealift reload failed");
        stage = "expeditionary transfer";
        CheckExpeditions(probe, countries);
        Require(authority.Query().Revision() == revision, "plan assessment changed shared session");
        std::cout << "ASSEMBLY_PLAN_POWER_OK player=CSD countries=GER,JAP heads=" << samples.size() << std::endl;
        return true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_PLAN_POWER_FAILED " << stage << ": " << error.what() << std::endl;
        return false;
    }
}

}
