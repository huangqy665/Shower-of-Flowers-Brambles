#pragma once

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include "algorithm_execution_budget.hpp"
#include "frozen_runtime_catalog.hpp"
#include "mechanism_ids.hpp"
#include "mechanism_value.hpp"

namespace dillen::tests::assembly_airborne_commitment {

using Value = kernel::MechanismValue;
using Object = Value::Object;
using List = Value::List;

inline Value Number(std::int64_t amount) { return Value(amount); }

inline Value Division(const std::string& key, const char* kind, double strength, bool aboard = false)
{
    const Value fitness(Object{{"strength", Value(strength)}, {"maximum", Value(1.0)},
        {"organisation", Value(1.0)}, {"ceiling", Value(1.0)}});
    const Value stats(Object{{"softness", Value(1.0)}, {"speed", Value(4.0)}, {"width", Value(1.0)}});
    const Value part(Object{{"kinds", Value(List{Value(kind)})}, {"fitness", Value(List{fitness})},
        {"stats", Value(List{stats})}});
    return Value(Object{{"key", Value(key)}, {"parts", Value(List{part})}, {"count", Number(1)},
        {"order", Value("none")}, {"bound", Value(List{})}, {"ready_at", Number(0)},
        {"places", Value(aboard ? List{} : List{Number(1)})}, {"reserved", Number(aboard ? 1 : 0)}});
}

inline bool Check(const kernel::FrozenRuntimeCatalog& catalog)
{
    const char* stage = "scheduler";
    try
    {
        const auto* definition = catalog.FindDefinition(kernel::StableMechanismDefinitionId(
            kernel::StableMechanismTypeId("dillen.ai.scheduler"), "dillen.ai.default"));
        if (!definition || definition->algorithm != kernel::StableAlgorithmId("dillen.ai.tick"))
            throw std::runtime_error("missing AI tick");
        const auto* algorithm = catalog.FindAlgorithm(definition->algorithm, definition->algorithmVersion);
        const auto* scripts = catalog.Scripts();
        if (!algorithm || !scripts) throw std::runtime_error("missing AI policy or prepared scripts");

        const Value border(Object{{"id", Number(2)}, {"war", Number(1)}, {"same", Number(5)},
            {"prepared", Value(true)}, {"infrastructure", Value(1.0)}});
        const Value region(Object{{"id", Number(1)}, {"edges", Value(List{})}, {"borders", Value(List{border})},
            {"covered", Number(1)}, {"battle", Number(0)}, {"multiple", Number(1)}});
        const auto run = [&](List units, List previous, int transports) {
            const auto count = static_cast<std::int64_t>(units.size());
            const Value frame(Object{{"hour", Number(1)}, {"stance", Number(2)}, {"air_possible", Number(transports)},
                {"assigned", Value(List{Number(1)})}, {"area_count", Number(1)}, {"region_count", Number(1)},
                {"regions", Value(List{region})}, {"previous", Value(std::move(previous))},
                {"count", Number(count)}, {"units", Value(std::move(units))},
                {"powers", Value(List{Value(Object{{"ours", Number(1)}, {"theirs", Number(1)}})})}});
            runtime::AlgorithmExecutionBudget budget(algorithm->executionPolicy);
            const auto charge = [&](std::size_t work) {
                return work <= UINT32_MAX && budget.Consume(static_cast<std::uint32_t>(work));
            };
            Value result;
            std::string message;
            if (!scripts->Invoke("agents_line", frame, kernel::MechanismValueKind::Object, charge, result, message))
                throw std::runtime_error(message);
            return std::get<Object>(result.data);
        };
        const auto verify = [](const Object& result, const Object& committed, const Object& held) {
            if (result.at("ready") != Value(true) || result.at("committed") != Value(committed)
                || result.at("held") != Value(held))
                throw std::runtime_error("unexpected commitment or reserve membership");
        };

        const auto infantry = Division("line", "infantry_brigade", 1.0);
        const auto airborne = Division("para", "paratrooper_brigade", 0.5);
        const Object line{{"line", Value(true)}};
        stage = "no local transport";
        verify(run({airborne, infantry}, {}, 0), line, {{"para", Value(true)}});
        stage = "transport assigned";
        verify(run({airborne, infantry}, {Value("para")}, 1), line, {});
        stage = "already aboard";
        verify(run({Division("para", "paratrooper_brigade", 1.0, true), infantry}, {Value("para")}, 0), line, {});

        stage = "reserve recall boundary";
        List units{airborne}, previous;
        Object committed, held;
        for (int index = 0; index < 15; ++index)
        {
            const auto key = "division." + std::to_string(index);
            units.push_back(Division(key, "infantry_brigade", 1.0));
            if (index < 4) previous.push_back(Value(key));
            (index < 4 ? held : committed).emplace(key, Value(true));
        }
        verify(run(std::move(units), std::move(previous), 1), committed, held);

        stage = "incomplete ordinary division";
        auto incomplete = std::get<Object>(infantry.data);
        incomplete.at("count") = Number(2);
        if (run({airborne, Value(std::move(incomplete))}, {}, 1).at("ready") != Value(false))
            throw std::runtime_error("missing regiment passed commitment");
        std::cout << "ASSEMBLY_AIRBORNE_COMMITMENT_OK" << std::endl;
        return true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_AIRBORNE_COMMITMENT_FAILED " << stage << " " << error.what() << std::endl;
        return false;
    }
}

}
