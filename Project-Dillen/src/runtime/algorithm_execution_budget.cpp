#include "algorithm_execution_budget.hpp"

namespace dillen::runtime {

AlgorithmExecutionBudget::AlgorithmExecutionBudget(
    kernel::AlgorithmExecutionPolicy policy
)
    : policy_(policy),
      started_(std::chrono::steady_clock::now())
{
}

AlgorithmBudgetStatus AlgorithmExecutionBudget::Status() const noexcept
{
    return report_.status;
}

AlgorithmBudgetReport AlgorithmExecutionBudget::Report() const noexcept
{
    auto snapshot = report_;
    const auto elapsed = std::chrono::duration_cast<
        std::chrono::microseconds
    >(std::chrono::steady_clock::now() - started_).count();
    snapshot.elapsedMicroseconds = elapsed <= 0
        ? 0
        : static_cast<std::uint64_t>(elapsed);
    snapshot.wallClockWarningExceeded = policy_.wallClockWarningMicroseconds > 0
        && snapshot.elapsedMicroseconds >= policy_.wallClockWarningMicroseconds;
    return snapshot;
}

}
