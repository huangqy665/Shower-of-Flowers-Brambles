#include "world_event.hpp"

#include <limits>
#include <stdexcept>
#include <utility>

namespace dillen::kernel {

void WorldEventQueue::PublishTransactionResult(
    std::uint64_t tick,
    std::uint64_t transactionSequence,
    const WorldTransactionResult& result,
    bool retainPayload
)
{
    if (!retainPayload)
    {
        const auto available = std::numeric_limits<std::uint64_t>::max()
            - nextSequence_;
        if (available != 0 && (!result || result.changes.size() < available))
        {
            nextSequence_ += result
                ? static_cast<std::uint64_t>(result.changes.size()) + 1 : 1;
            return;
        }
    }
    if (result)
    {
        Publish(
            tick,
            transactionSequence,
            WorldTransactionCommittedEvent{
                result.mechanism.changedInstances,
                result.changes.size()
            }
        );
        for (const WorldChange& change : result.changes)
        {
            std::visit(
                [this, tick, transactionSequence](const auto& value)
                {
                    Publish(tick, transactionSequence, value);
                },
                change
            );
        }
        return;
    }
    Publish(
        tick,
        transactionSequence,
        WorldTransactionRejectedEvent{
            result.status,
            result.mechanism.status,
            result.commandIndex,
            result.subject,
            result.mechanism.target
        }
    );
}

std::vector<WorldEvent> WorldEventQueue::Drain()
{
    std::vector<WorldEvent> drained;
    drained.swap(pending_);
    return drained;
}

void WorldEventQueue::Clear()
{
    pending_.clear();
    nextSequence_ = 1;
}

bool WorldEventQueue::Empty() const noexcept
{
    return pending_.empty();
}

std::size_t WorldEventQueue::Size() const noexcept
{
    return pending_.size();
}

std::uint64_t WorldEventQueue::NextSequence() const noexcept
{
    return nextSequence_;
}

const std::vector<WorldEvent>& WorldEventQueue::Pending() const noexcept
{
    return pending_;
}

void WorldEventQueue::Publish(
    std::uint64_t tick,
    std::uint64_t transactionSequence,
    WorldEventPayload payload
)
{
    if (nextSequence_ == std::numeric_limits<std::uint64_t>::max())
    {
        throw std::overflow_error("world event sequence exhausted");
    }
    pending_.push_back({
        nextSequence_++,
        tick,
        transactionSequence,
        std::move(payload)
    });
}

}
