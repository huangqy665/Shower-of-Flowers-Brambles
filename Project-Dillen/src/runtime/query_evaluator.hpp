#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "query_binding.hpp"
#include "semantic_query_context.hpp"

namespace dillen::runtime {

class AlgorithmExecutionBudget;
class WorldQuerySnapshot;

enum class QueryEvaluationStatus
{
    Ok,
    Missing,
    Empty,
    Fault,
    BudgetExceeded
};

struct QuerySubject
{
    kernel::QuerySubjectKind kind = kernel::QuerySubjectKind::Entity;
    std::uint64_t id = 0;
};

struct QueryEvaluationItem
{
    // The subject selected by the Query before its terminal was read. This is
    // the stable identity a collection presenter uses across insertions and
    // removals; deriving a key from the displayed value would merge distinct
    // subjects that happen to show the same value.
    SemanticScopeSubject subject;
    kernel::MechanismValue value;
};

struct QueryEvaluationResult
{
    QueryEvaluationStatus status = QueryEvaluationStatus::Ok;
    std::string message;
    // The binding's declaration, on every outcome that is not Ok.
    //
    // A runtime failure happens in a frame, with no document open and no
    // parser in the process. The span is the only thing that can turn "a
    // Query Binding faulted" into "the binding on line 12 of
    // assets/province_panel.dasset faulted" -- and, when that asset was
    // generated, into the corpus line behind it.
    source::SourceSpan span;
    std::vector<QueryEvaluationItem> items;
    std::int64_t scaled = 0;
    kernel::MechanismValueKind valueKind =
        kernel::MechanismValueKind::Null;
    std::size_t visited = 0;

    explicit operator bool() const noexcept
    {
        return status == QueryEvaluationStatus::Ok;
    }
};

QueryEvaluationResult EvaluateQueryBinding(
    const kernel::CompiledQueryBinding& binding,
    const WorldQuerySnapshot& query,
    const kernel::FrozenRuntimeCatalog& catalog,
    QuerySubject subject,
    AlgorithmExecutionBudget& budget,
    const std::vector<std::optional<std::vector<kernel::MechanismReference>>>& roles = {},
    const kernel::MechanismValue::Object* inputs = nullptr
);

}
