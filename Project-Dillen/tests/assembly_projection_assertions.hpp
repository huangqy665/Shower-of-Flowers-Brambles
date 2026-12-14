#pragma once

#include "algorithm_execution_budget.hpp"
#include "assembly_diplomacy_list_cases.hpp"
#include "assembly_embargo_cases.hpp"
#include "assembly_licence_projection_cases.hpp"
#include "assembly_map_projection_cases.hpp"
#include "query_evaluator.hpp"
#include "standalone_session.hpp"

namespace dillen::tests {

inline bool CheckAssemblyProjectionContracts(const host::StandaloneSession& session, std::string& message)
{
    using Value = kernel::MechanismValue;
    using Object = Value::Object;
    using List = Value::List;
    const auto integer = [](std::int64_t value) { return Value(value); };
    const auto compile = [&](const char* name, kernel::CompiledQueryBinding& output) {
        for (const auto& asset : session.PresentationAssets())
            for (const auto& query : asset.queries)
                if (query.name == name)
                    return kernel::CompileQueryBinding(query.binding, session.Catalog(), output, message);
        message = std::string("missing projection: ") + name;
        return false;
    };
    const auto evaluate = [&](const kernel::CompiledQueryBinding& query, const Object& inputs,
                              std::uint32_t limit = 50000) {
        kernel::AlgorithmExecutionPolicy policy;
        policy.instructionBudget = limit;
        runtime::AlgorithmExecutionBudget budget(policy);
        return runtime::EvaluateQueryBinding(query, session.Runtime().Query(), session.Catalog(),
            {kernel::QuerySubjectKind::World, 0}, budget, {}, &inputs);
    };
    kernel::CompiledQueryBinding words;
    if (!compile("diplomacy.declaration_snapshot.words", words)) return false;
    const List provinces{
        Value(Object{{"span", integer(30)}, {"edges_in_source_order", Value(List{integer(1)})}}),
        Value(Object{{"span", integer(120)}, {"edges_in_source_order", Value(List{})}})};
    const auto encoded = evaluate(words, {{"declaration_provinces", Value(provinces)}});
    const std::vector<std::int64_t> expected{2, 1, 1, 4, 0};
    if (!encoded || encoded.items.size() != expected.size())
    { message = "declaration graph encoding: " + encoded.message; return false; }
    for (std::size_t index = 0; index < expected.size(); ++index)
    {
        const Object row{{"id", integer(static_cast<std::int64_t>(index) + 1)}, {"word", integer(expected[index])}};
        if (encoded.items[index].value != Value(row))
        { message = "declaration graph word or stable row ID differs at " + std::to_string(index); return false; }
    }
    kernel::CompiledQueryBinding spread;
    if (!compile("diplomacy.embargo.spread_milli", spread)) return false;
    for (const auto& sample : AssemblyEmbargoCases())
    {
        const auto result = evaluate(spread, sample.inputs, sample.instructionBudget);
        if (result.status != sample.status || (sample.spread
                ? result.items.size() != 1 || result.items.front().value != Value(*sample.spread)
                : !result.items.empty()))
        {
            message = std::string("embargo projection ") + sample.name + ": " + result.message;
            return false;
        }
    }
    return CheckLicenceProjectionCases(session, compile, evaluate, message)
        && CheckMapProjectionCases(session, compile, evaluate, message)
        && CheckDiplomacyListCases(session, message);
}

}
