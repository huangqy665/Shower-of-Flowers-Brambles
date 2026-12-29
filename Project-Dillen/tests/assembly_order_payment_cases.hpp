#pragma once

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <map>
#include <string>
#include <utility>
#include <variant>
#include <vector>
#include "assembly_model_cases.hpp"

namespace dillen::tests::assembly_order_payment {

using assembly_model::Countries;
using assembly_model::Entity;
using assembly_model::Integer;
using assembly_model::List;
using assembly_model::Milli;
using assembly_model::Object;
using assembly_model::Origin;
using assembly_model::projects;
using assembly_model::QueueAudit;
using assembly_model::Require;
using assembly_model::Scenario;
using assembly_model::Value;
using Save = std::vector<std::uint8_t>;

inline constexpr const char* tags[]{"JAP", "CHI", "FRA", "ENG"};
inline constexpr Integer originDay = (1936 - 1) * 365;

inline void Expect(const Object& row, const char* key, const Value& expected, const std::string& label)
{
    const auto* actual = row.get(key);
    Require(actual && *actual == expected, label + " " + key + " expected=" + Scenario::Describe(&expected)
        + " actual=" + Scenario::Describe(actual));
}

inline Integer Raw(const Object& row, const char* key, const std::string& label)
{
    const auto* value = row.get(key);
    const auto* number = value ? std::get_if<Integer>(&value->data) : nullptr;
    Require(number, label + " missing integer " + key + " actual=" + Scenario::Describe(value));
    return *number;
}

inline const Object& Line(const List& queue, std::size_t index)
{
    return std::get<Object>(queue.at(index).data);
}

inline Integer Progress(const Object& line, const std::string& label)
{
    const auto base = Milli(line.at("progress"));
    const auto remainder = line.get("progress_remainder_milli") ? Raw(line, "progress_remainder_milli", label) : 0;
    Require(base >= 0 && base % 10 == 0 && remainder >= 0 && remainder < 10,
        label + " progress_milli=" + std::to_string(base) + " remainder=" + std::to_string(remainder));
    Expect(line, "progress", Value(static_cast<double>(base / 10) / 100.0), label);
    return base + remainder;
}

struct Account
{
    static constexpr Integer scale = 32768;
    Integer pool, free;
    const bool withFree;
    Integer spent{};

    explicit Account(const Object& journal, const std::string& tag)
        : pool(Raw(journal, "opening_pool_q15", tag)), free(Raw(journal, "opening_free_q15", tag)), withFree(free > 0)
    {
        Require(pool >= 0 && free >= 0, tag + " negative opening allocation");
    }

    Integer Fund(Integer cost)
    {
        if (pool <= 0) return 0;
        const Integer need = cost * scale / 1000;
        if (need <= 0) return 1000;
        if (!withFree)
        {
            const Integer share = std::min(scale, pool * scale / need);
            spent += (share * need / scale) * 1000 / scale;
            pool -= need;
            return share * 1000 / scale;
        }
        const Integer first = std::min(scale, std::max<Integer>(0, free) * scale / need);
        const Integer provided = first * need / scale;
        pool -= provided;
        free -= provided;
        Integer amount = first * 1000 / scale;
        if (first < scale && pool > 0)
        {
            const Integer rest = std::min(scale, pool * scale / (need - provided));
            const Integer extra = rest * (scale - first) / scale;
            spent += (extra * need / scale) * 1000 / scale;
            pool -= need - provided;
            amount += extra * 1000 / scale;
            if (amount >= 999) amount = 1000;
        }
        return amount;
    }
};

struct Snapshot
{
    List queue, completed;
    Object knowledge, journal;
    Integer nextId;

    Snapshot(const Scenario& state, Entity country)
        : queue(state.Field<List>(country, projects, "production")),
          completed(state.Field<List>(country, projects, "completed")),
          knowledge(state.Field<Object>(country, projects, "knowledge")),
          journal(state.Field<Object>(country, "dillen.country.daily", "production_spending")),
          nextId(state.Field<Integer>(country, projects, "next_id")) {}
};

inline void Reload(const Scenario& state, const Save& bytes, const std::string& label)
{
    const auto loaded = persistence::RuntimePersistenceService{}.Load(state.engine, bytes);
    Require(static_cast<bool>(loaded), label + " load: " + loaded.message);
}

inline void RoundTrip(const Scenario& state, const Countries& countries, const std::string& label)
{
    const auto tick = state.engine.Query().Tick();
    std::map<std::string, Snapshot> before;
    for (const auto* tag : tags) before.emplace(tag, Snapshot(state, countries.at(tag)));
    Save bytes;
    const auto saved = persistence::RuntimePersistenceService{}.Save(state.engine, bytes);
    Require(saved && !bytes.empty(), label + " save: " + saved.message);
    Reload(state, bytes, label);
    Require(state.engine.Query().Tick() == tick, label + " tick changed");
    for (const auto& [tag, prior] : before)
    {
        const Snapshot current(state, countries.at(tag));
        Require(current.queue == prior.queue && current.completed == prior.completed && current.nextId == prior.nextId,
            label + " " + tag + " queue, deliveries or next_id changed");
        Require(current.knowledge == prior.knowledge && current.journal == prior.journal,
            label + " " + tag + " practical or production_spending changed");
    }
}

inline double AvailableManpower(const Scenario& state, Entity country)
{
    return std::get<double>(state.Field<Object>(country, "dillen.country.stockpiles", "amounts").at("manpower").data);
}

inline void ReleaseRecruits(const Scenario& state, Entity country, Entity world)
{
    constexpr auto program = "dillen.assembly.reorg::disband";
    const auto initial = AvailableManpower(state, country);
    std::vector<Entity> formations;
    for (const auto member : state.Related(country, "dillen.country.force_node"))
        if (state.Field<std::string>(member, "dillen.force.node", "kind") == "division") formations.push_back(member);
    for (const auto formation : formations)
    {
        if (AvailableManpower(state, country) >= 6.0) break;
        const auto request = state.Arguments(formation, {country, world});
        if (state.Predicate(program, request)) state.Apply(program, request);
    }
    const auto available = AvailableManpower(state, country);
    std::cout << "ASSEMBLY_ORDER_RECRUITS FRA initial=" << initial << " after_disband=" << available << std::endl;
    Require(available >= 6.0, "FRA cannot fund two militia orders");
}

inline void Order(const Scenario& state, Entity country, Entity world)
{
    const Snapshot before(state, country);
    auto arguments = state.Arguments(country, {world});
    arguments.inputs["request"] = Value(Object{{"key", Value("militia_brigade")}, {"serial", Value(Integer{1})},
        {"parallel", Value(Integer{1})}, {"reserve", Value(false)}});
    state.Apply("dillen.assembly.production::order_unit", arguments);
    const Snapshot after(state, country);
    Require(after.queue.size() == before.queue.size() + 1 && after.nextId == before.nextId + 1
        && std::equal(before.queue.begin(), before.queue.end(), after.queue.begin())
        && before.journal == after.journal && before.completed == after.completed && before.knowledge == after.knowledge,
        "FRA order did not append exactly once or changed settlement");
    const auto& line = Line(after.queue, before.queue.size());
    Expect(line, "id", Value(before.nextId), "FRA added order");
    Expect(line, "key", Value("militia_brigade"), "FRA added order");
    Expect(line, "kind", Value("military"), "FRA added order");
    Require(Progress(line, "FRA added order") == 0 && Raw(line, "cost_milli", "FRA added order") > 0,
        "FRA added order missing fresh quote");
}

inline void Opening(const Scenario& state, const Countries& countries)
{
    for (const std::string tag : tags)
    {
        const auto& queue = state.Field<List>(countries.at(tag), projects, "production");
        std::size_t index = 0;
        for (const auto& order : assembly_model::constructions1936)
        {
            if (tag != order.tag) continue;
            const auto label = tag + "_1936.txt:" + std::to_string(order.line);
            Require(index < queue.size(), label + " missing opening order");
            const auto& line = Line(queue, index++);
            Expect(line, "kind", Value("military"), label);
            Expect(line, "key", Value(order.key), label);
            Expect(line, "name", Value(order.name), label);
            Expect(line, "oob_country", Value(tag), label);
            Expect(line, "remaining", Value(Integer{1}), label);
            const auto cost = Raw(line, "cost_milli", label);
            Expect(line, "cost", Value(QueueAudit::CentProjection(cost)), label);
            const auto days = Milli(line.at("duration"));
            Require(cost > 0 && days > 0 && days % 1000 == 0
                && Progress(line, label) == std::max<Integer>(0, days - order.daysLeft * 1000), label + " opening quote/progress");
        }
        Require(index == queue.size(), tag + " unexpected opening queue size=" + std::to_string(queue.size()));
    }
}

inline void NearCompletion(const Scenario& state, Entity country)
{
    auto queue = state.Field<List>(country, projects, "production");
    Require(queue.size() >= 2, "ENG missing destroyer pair");
    auto& first = std::get<Object>(queue[0].data);
    auto& second = std::get<Object>(queue[1].data);
    Expect(first, "key", Value("destroyer"), "ENG first");
    Expect(second, "key", Value("destroyer"), "ENG second");
    const auto duration = Milli(first.at("duration"));
    Require(duration > 0 && duration % 1000 == 0, "ENG invalid duration");
    first["progress"] = Value(static_cast<double>(duration / 10 - 1) / 100.0);
    first["progress_remainder_milli"] = Value(Integer{9});
    second["progress_remainder_milli"] = Value(Integer{7});
    const auto component = kernel::StableComponentTypeId(projects);
    const auto slot = state.engine.Catalog().ResolveComponentFieldSlot(component, 1, "production");
    Require(slot.has_value(), "ENG missing production field");
    kernel::WorldTransaction setup;
    setup.commands.push_back(kernel::WorldCommand::SetComponentField(country, component, *slot, Value(std::move(queue))));
    Require(static_cast<bool>(state.engine.ApplyImmediate(setup, state.engine.Query().Tick())), "ENG near-completion setup");
}

inline void Hour(const Scenario& state)
{
    const auto tick = state.engine.Query().Tick() + 1;
    const auto result = state.engine.RunTick(tick);
    for (const auto& call : state.engine.LastTickAlgorithms().invocations)
        Require(static_cast<bool>(call), "tick=" + std::to_string(tick)
            + " line=" + std::to_string(call.sourceSpan.begin.line) + " " + call.message);
    Require(result && result.tick == tick && state.engine.Query().Tick() == tick, "tick failed=" + std::to_string(tick));
}

inline void Delivery(const Scenario& state, Entity country, const Snapshot& before, const Snapshot& after,
    const std::vector<Entity>& forces, Integer amount)
{
    const auto& first = Line(before.queue, 0);
    const auto& id = first.at("id");
    for (const auto& entry : after.queue)
        Require(std::get<Object>(entry.data).at("id") != id, "ENG delivered project still queued");
    Integer deliveries = 0;
    for (const auto& value : after.completed)
    {
        const auto& ready = std::get<Object>(value.data);
        if (!ready.get("project_id") || ready.at("project_id") != id) continue;
        Expect(ready, "state", Value("ready_military"), "ENG delivery");
        Expect(ready, "name", first.at("name"), "ENG delivery");
        Expect(ready, "progress", first.at("duration"), "ENG delivery");
        Expect(ready, "cost_milli", first.at("cost_milli"), "ENG delivery");
        Expect(ready, "status_milli", Value(amount), "ENG delivery");
        ++deliveries;
    }
    for (const auto unit : state.Related(country, "dillen.country.force_node"))
    {
        if (state.Field<std::string>(unit, assembly_model::node, "kind") != "ship") continue;
        const auto& values = state.Field<Object>(unit, assembly_model::node, "values");
        if (!values.get("name") || values.at("name") != first.at("name")
            || std::find(forces.begin(), forces.end(), unit) != forces.end()) continue;
        const auto& part = Line(std::get<List>(first.at("parts").data), 0);
        Expect(values, "type", part.at("definition"), "ENG deployed ship");
        Expect(values, "historical_model", part.at("historical_model"), "ENG deployed ship");
        ++deliveries;
    }
    Require(deliveries == 1, "ENG expected one completed or deployed destroyer, actual=" + std::to_string(deliveries));
}

inline void Reprice(const QueueAudit& audit, Entity country, const Snapshot& before, const Snapshot& after)
{
    const auto& prior = Line(before.queue, 1);
    const auto& current = Line(after.queue, 0);
    Expect(current, "id", prior.at("id"), "ENG second destroyer");
    Expect(current, "parts", prior.at("parts"), "ENG second destroyer");
    const auto* definition = audit.catalog.Find(kernel::StableStaticDefinitionTypeId("dillen.unit.definition"),
        "dillen.unit.destroyer");
    const auto* rules = audit.catalog.Find(kernel::StableStaticDefinitionTypeId("dillen.technology.rules"),
        "dillen.technology.rules.native");
    Require(definition && rules, "missing destroyer or practical rules");
    const auto& category = std::get<std::string>(definition->fields.at("on_completion").data);
    const auto gain = Milli(definition->fields.at("completion_size"));
    const auto divisor = Milli(rules->fields.at("gain_divisor"));
    const auto maximum = Milli(rules->fields.at("maximum_ability"));
    const auto oldAbility = Milli(before.knowledge.at(category));
    const auto scale = divisor > 0 ? std::max<Integer>(1000, oldAbility * 1000 / divisor) : 1000;
    const auto ability = std::clamp<Integer>(oldAbility + gain * 1000 / scale, 0, maximum);
    const auto label = "ENG " + category + " prior_milli=" + std::to_string(oldAbility)
        + " expected_milli=" + std::to_string(ability);
    Require(ability > oldAbility, label + " no practical gain");
    Expect(after.knowledge, category.c_str(), Value(static_cast<double>(ability) / 1000.0), label);
    Expect(current, "practice_category", Value(category), label);
    Expect(current, "practice_value", Value(static_cast<double>(ability) / 1000.0), label);
    const auto& part = Line(std::get<List>(prior.at("parts").data), 0);
    Integer levels = 0;
    for (const auto& component : Origin(part, "component_levels")) levels += std::get<Integer>(component.second.data);
    const auto efficiency = audit.Modifier(country, "industrial_efficiency") + audit.TechnologyEfficiency(country);
    const auto speed = 1000 + audit.Modifier(country, "naval_build_speed");
    const auto recruitment = audit.Modifier(country, "unit_recruitment_time");
    const auto factor = [&](Integer practical) {
        return 1000 + levels * 10 - std::min<Integer>(990, assembly_model::PracticalDiscount(practical) + efficiency);
    };
    const auto base = Milli(definition->fields.at("build_cost_ic"));
    const auto cost = factor(ability) * base / 1000;
    const auto time = std::max<Integer>(50, speed * (factor(ability) + recruitment) / 1000);
    const auto days = time * Milli(definition->fields.at("build_time")) / 1000000;
    Expect(current, "practice_modifier_milli", Value(efficiency), label);
    Expect(current, "cost_milli", Value(cost), label);
    Expect(current, "cost", Value(QueueAudit::CentProjection(cost)), label);
    Expect(current, "duration", Value(static_cast<double>(days)), label);
    const auto previous = Raw(prior, "cost_milli", label);
    Require(cost < previous && cost < factor(oldAbility) * base / 1000, label + " practical did not lower price");
    std::cout << "ASSEMBLY_ORDER_PAYMENT_REPRICE " << label << " cost_milli=" << previous << "->" << cost
        << " days=" << days << std::endl;
}

inline void Settlement(const std::string& tag, const Snapshot& before, const Snapshot& after,
    const QueueAudit& audit, const std::vector<Entity>& forces)
{
    const auto country = audit.countries.at(tag);
    const auto& journal = after.journal;
    Expect(journal, "day", Value(originDay + 1), tag);
    Account account(journal, tag);
    const auto details = tag + " opening_pool_q15=" + std::to_string(account.pool)
        + " opening_free_q15=" + std::to_string(account.free);
    const bool finishing = tag == "ENG";
    const auto count = before.queue.size();
    Require(after.queue.size() >= count - (finishing ? 1 : 0), details + " unexpected queue loss");
    Integer funded = 0, partial = 0;
    for (std::size_t index = 0; index < count; ++index)
    {
        const auto& line = Line(before.queue, index);
        const bool deliver = finishing && index == 0;
        const auto& current = deliver ? line : Line(after.queue, finishing ? index - 1 : index);
        const auto label = details + " order=" + std::to_string(index + 1) + " id=" + Scenario::Describe(line.get("id"))
            + " key=" + Scenario::Describe(line.get("key"));
        Expect(current, "id", line.at("id"), label);
        Expect(current, "key", line.at("key"), label);
        const bool military = line.at("kind") == Value("military");
        const auto cost = military || line.get("cost_milli") ? Raw(line, "cost_milli", label)
            : (account.pool > 0 ? Milli(current.at("cost")) : 0);
        const auto previous = Progress(line, label);
        const auto amount = account.Fund(cost);
        const auto expected = previous + amount;
        const auto trace = label + " cost_milli=" + std::to_string(cost) + " prior_milli=" + std::to_string(previous)
            + " paid_progress_milli=" + std::to_string(amount) + " expected_spent_raw=" + std::to_string(account.spent);
        if (amount > 0) ++funded;
        if (amount > 0 && amount < 1000) ++partial;
        if (deliver)
        {
            Require(previous + 1 == Milli(line.at("duration")) && amount > 0 && account.spent > 0,
                trace + " ENG fixture did not receive a paid completion");
            Delivery(audit.state, country, before, after, forces, amount);
            continue;
        }
        const auto actual = Progress(current, trace);
        Require(actual == expected, trace + " expected_progress_milli=" + std::to_string(expected)
            + " actual_progress_milli=" + std::to_string(actual));
        if (amount > 0) Expect(current, "status_milli", Value(amount), trace);
        if (military && !finishing)
        {
            Expect(current, "cost_milli", Value(cost), trace);
            Expect(current, "cost", Value(QueueAudit::CentProjection(cost)), trace);
            Expect(current, "duration", line.at("duration"), trace);
        }
    }
    Expect(journal, "production_spent_raw", Value(account.spent), details + " orders=" + std::to_string(count));
    Require(!journal.get("reprice_pending"), details + " reprice still pending");
    std::cout << "ASSEMBLY_ORDER_PAYMENT_DAY " << details << " orders=" << count << " funded=" << funded
        << " partial=" << partial << " production_spent_raw=" << account.spent << std::endl;
    if (finishing) Reprice(audit, country, before, after);
}

inline bool Check(host::StandaloneSession& session, const Countries& countries, std::uint64_t worldId,
    const kernel::AlgorithmExecutionPolicy& policy, const kernel::AlgorithmExecutionPolicy& commandPolicy, const Save& opening)
{
    std::string stage = "opening";
    try
    {
        const auto revision = session.Runtime().Query().Revision();
        world::AuthoritativeWorld branch;
        runtime::KernelRuntime sandbox(branch, session.Runtime().Catalog(), runtime::WorldEventRetention::DispatchOnly);
        const Scenario state{sandbox, policy, commandPolicy};
        const Entity world{worldId};
        Reload(state, opening, stage);
        assembly_model::RequireOpening(state, world, originDay);
        Opening(state, countries);
        stage = "FRA release existing manpower";
        ReleaseRecruits(state, countries.at("FRA"), world);
        stage = "FRA second order";
        Order(state, countries.at("FRA"), world);
        std::map<std::string, List> admitted;
        for (const auto* tag : tags) admitted.emplace(tag, state.Field<List>(countries.at(tag), projects, "production"));
        stage = "before midnight";
        for (int hour = 1; hour < 24; ++hour) Hour(state);
        for (const auto& [tag, original] : admitted)
        {
            const auto& queue = state.Field<List>(countries.at(tag), projects, "production");
            Require(queue.size() >= original.size(), tag + " orders lost before midnight");
            for (std::size_t index = 0; index < original.size(); ++index)
            {
                const auto& prior = Line(original, index);
                const auto& line = Line(queue, index);
                const auto label = tag + " before midnight order=" + std::to_string(index + 1);
                Expect(line, "id", prior.at("id"), label);
                Expect(line, "key", prior.at("key"), label);
                Expect(line, "cost_milli", prior.at("cost_milli"), label);
                Require(Progress(line, label) == Progress(prior, label), label + " premature payment");
            }
        }
        const auto england = countries.at("ENG");
        NearCompletion(state, england);
        RoundTrip(state, countries, stage);
        std::map<std::string, Snapshot> before;
        for (const auto* tag : tags) before.emplace(tag, Snapshot(state, countries.at(tag)));
        const auto forces = state.Related(england, "dillen.country.force_node");
        stage = "midnight";
        Hour(state);
        assembly_model::Results results;
        const auto technologies = assembly_model::Technologies(results, session.StaticDefinitions());
        Require(results.failures.empty(), "model catalog");
        const QueueAudit audit{results, state, countries, session.StaticDefinitions(), technologies};
        for (const std::string tag : tags)
        {
            stage = "settlement " + tag;
            Settlement(tag, before.at(tag), Snapshot(state, countries.at(tag)), audit, forces);
        }
        stage = "after midnight";
        RoundTrip(state, countries, stage);
        stage = "FRA continue after reload";
        Order(state, countries.at("FRA"), world);
        Require(session.Runtime().Query().Revision() == revision, "parent world changed");
        std::cout << "ASSEMBLY_ORDER_PAYMENT historical=14 additional=1 delivered=1 repriced=1 reloads=2 continued=1"
            << std::endl;
        return true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_ORDER_PAYMENT_FAILED " << stage << ": " << error.what() << std::endl;
        return false;
    }
}

}
