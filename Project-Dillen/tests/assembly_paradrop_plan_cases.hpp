#pragma once

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>
#include "algorithm_execution_budget.hpp"
#include "frozen_runtime_catalog.hpp"
#include "mechanism_ids.hpp"
#include "mechanism_value.hpp"

namespace dillen::tests::assembly_paradrop_plan {

using Value = kernel::MechanismValue;
using Kind = kernel::MechanismValueKind;
using Object = Value::Object;
using List = Value::List;

inline Value Number(std::int64_t amount) { return Value(amount); }

inline Value Part(const char* kind, double softness = 1.0, bool allowed = true, double organisation = 1.0)
{
    return Value(Object{{"kind", Value(kind)}, {"softness", Value(softness)}, {"allowed", Value(allowed)},
        {"organisation", Value(organisation)}, {"most", Value(1.0)}});
}

inline Value Flight(const char* key, int base, int range, List passengers, int loaded = 0, bool own = true)
{
    return Value(Object{{"key", Value(key)}, {"base", Number(base)}, {"range", Number(range)},
        {"level", Number(1)}, {"own", Number(own ? 1 : 0)}, {"loaded", Number(loaded)},
        {"passengers", Value(std::move(passengers))}});
}

inline Value Site(int id, int naval, int size, int defenders = 0, bool depot = false, int capital = 0, int air = 0)
{
    return Value(Object{{"id", Number(id)}, {"naval", Number(naval)}, {"air", Number(air)},
        {"size", Number(size)}, {"defenders", Number(defenders)}, {"depot", Value(depot)},
        {"capital", Number(capital)}, {"continents", Value(List{Value("target")})}});
}

inline void CheckDispatch(const kernel::FrozenRuntimeCatalog& catalog, const char* entry)
{
    const auto* program = catalog.FindContextProgram(kernel::StableContextProgramId(entry));
    if (!program || program->entries.size() != 1 || !program->entries.front().transaction.effects.resolved)
        throw std::runtime_error(std::string("missing dispatch: ") + entry);
    using Block = kernel::AlgorithmSemanticEffectBlock;
    std::vector<const Block*> pending{&program->entries.front().transaction.effects.block};
    bool embark = false, order = false;
    while (!pending.empty())
    {
        const auto* block = pending.back();
        pending.pop_back();
        if (block->templateCall && block->templateCall->program)
            pending.push_back(&block->templateCall->program->body);
        for (const auto& child : block->blocks) pending.push_back(&child);
        for (const auto& effect : block->effects)
        {
            if (effect.kind != kernel::AlgorithmSemanticEffectKind::InvokeContext
                || effect.contextNamespace != "dillen.force.missions" || !effect.operand
                || !effect.callIfEligible || !effect.invocationRoles.count("actor")) continue;
            const auto& id = effect.operand->nodes.at(effect.operand->root).constant;
            if (id == Value("air_embark") && effect.invocationRoles.count("carrier")) embark = true;
            if (id == Value("air_order") && effect.invocationRoles.count("destination"))
                for (const auto& input : effect.invocationArguments)
                    if (input.name == "request") order = true;
        }
    }
    if (!embark || !order) throw std::runtime_error(std::string("missing guarded mission calls: ") + entry);
}

inline bool Check(const kernel::FrozenRuntimeCatalog& catalog)
{
    const char* stage = "mounted orders";
    try
    {
        for (const auto* name : {"dillen.ai.paradrops::subordinate", "dillen.ai.paradrops::airborne",
                 "dillen.force.missions::air_embark", "dillen.force.missions::air_reach",
                 "dillen.force.missions::air_order", "dillen.force.missions::air_disembark"})
            if (!catalog.FindContextProgram(kernel::StableContextProgramId(name)))
                throw std::runtime_error(std::string("missing ") + name);
        CheckDispatch(catalog, "dillen.ai.lua.agents::full");
        CheckDispatch(catalog, "dillen.ai.lua.agents::war");
        CheckDispatch(catalog, "dillen.ai.delegated::hour");
        const auto* definition = catalog.FindDefinition(kernel::StableMechanismDefinitionId(
            kernel::StableMechanismTypeId("dillen.ai.scheduler"), "dillen.ai.default"));
        if (!definition || definition->algorithm != kernel::StableAlgorithmId("dillen.ai.tick"))
            throw std::runtime_error("missing AI tick");
        const auto* algorithm = catalog.FindAlgorithm(definition->algorithm, definition->algorithmVersion);
        const auto* scripts = catalog.Scripts();
        if (!algorithm || !scripts) throw std::runtime_error("missing AI policy or prepared scripts");
        const auto invoke = [&](const char* entry, Object frame, Kind kind) {
            runtime::AlgorithmExecutionBudget budget(algorithm->executionPolicy);
            const auto charge = [&](std::size_t work) {
                return work <= UINT32_MAX && budget.Consume(static_cast<std::uint32_t>(work));
            };
            Value result;
            std::string message;
            if (!scripts->Invoke(entry, Value(std::move(frame)), kind, charge, result, message))
                throw std::runtime_error(message);
            return result;
        };
        const auto airborne = [&](List parts, int count) {
            return invoke("agents_airborne", {{"parts", Value(std::move(parts))}, {"count", Number(count)}},
                Kind::Boolean) == Value(true);
        };
        const auto plan = [&](List flights, List sites, const char* continent = "target") {
            const Value enemy(Object{{"sites", Value(std::move(sites))}});
            const auto result = invoke("agents_paradrops", {{"flights", Value(std::move(flights))},
                {"home", Value(List{Value(continent)})}, {"enemies", Value(List{enemy})}}, Kind::List);
            return std::get<List>(result.data);
        };
        const auto verify = [](const List& orders, const char* key, int province, bool embark) {
            if (orders.size() != 1) throw std::runtime_error("expected one assignment");
            const auto& order = std::get<Object>(orders.at(0).data);
            if (order.at("flight") != Value(key) || order.at("army") != Value("para")
                || order.at("province") != Number(province) || order.at("embark") != Value(embark)
                || std::get<std::int64_t>(order.at("hours").data) <= 0)
                throw std::runtime_error("incorrect paradrop assignment");
        };

        stage = "airborne role and readiness";
        const auto para = Part("paratrooper_brigade");
        const auto support = Part("air_engineer_brigade");
        if (!airborne({para, support}, 2) || airborne({support}, 1) || airborne({para}, 2)
            || airborne({para, Part("marine_brigade")}, 2) || airborne({Part("paratrooper_brigade", 0.499)}, 1)
            || airborne({para, Part("infantry_brigade", 1.0, false)}, 2)
            || airborne({Part("paratrooper_brigade", 1.0, true, 0.0)}, 1))
            throw std::runtime_error("role, equipment or organisation mismatch");

        stage = "enemy ports and range";
        const auto plane = Flight("plane", 1, 200, {Value("para")});
        const auto port = Site(2, 1, 5);
        verify(plan({plane}, {Site(3, 5, 6), Site(4, 6, 1, 1), Site(5, 4, 0), port}), "plane", 2, true);
        verify(plan({plane}, {Site(3, 6, 2), Site(2, 1, 5, 0, true)}), "plane", 2, true);
        verify(plan({plane}, {Site(3, 0, 9, 0, false, 1, 1000)}), "plane", 3, true);
        if (!plan({Flight("short", 1, 38, {Value("para")})}, {port}).empty()
            || !plan({plane}, {Site(3, 0, 1, 0, false, 1)}).empty() || !plan({plane}, {}).empty())
            throw std::runtime_error("unreachable or unscored objective");

        stage = "authority and matching";
        const auto allied = Flight("allied", 1, 39, {Value("para")}, 0, false);
        verify(plan({allied}, {port}), "allied", 2, true);
        verify(plan({Flight("far", 4, 200, {Value("para")}), plane}, {port, Site(3, 1, 1)}), "plane", 2, true);
        verify(plan({Flight("loaded", 1, 200, {Value("para")}, 1)}, {port}), "loaded", 2, false);
        if (!plan({allied}, {port}, "other").empty()
            || !plan({Flight("mixed", 1, 200, {Value("para")}, 2)}, {port}).empty()
            || !plan({Flight("empty", 1, 200, {})}, {port}).empty())
            throw std::runtime_error("foreign staging or incomplete passenger authority");

        const auto type = kernel::StableStaticDefinitionTypeId("dillen.unit.definition");
        const auto brigade = kernel::StableStaticDefinitionId(type, "dillen.unit.paratrooper_brigade");
        std::cout << "ASSEMBLY_PARADROP_PLAN_OK controlled=passed natural="
                  << (catalog.FindStaticDefinition(brigade) ? "definition_present" : "no_paratrooper_definition")
                  << std::endl;
        return true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_PARADROP_PLAN_FAILED " << stage << " " << error.what() << std::endl;
        return false;
    }
}

}
