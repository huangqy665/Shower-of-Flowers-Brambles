#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <unordered_map>

namespace dillen::runtime {

// How parallel evaluation of each Effect Block has gone, so that a block whose
// iterations keep depending on each other, or which runs no faster on worker
// threads, goes back to running in place for a while.
//
// It decides only WHETHER a block's iterations are tried on worker threads.
// What they produce is the serial result either way, so nothing here reaches
// authoritative output: timings differ from run to run and the world does not.
class ParallelBlockHistory
{
public:
    // False while the block is backing off. Each call during a back-off
    // counts one execution of the block.
    bool ShouldTry(const void* block)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto& entry = entries_[block];
        if (entry.skip == 0) return true;
        --entry.skip;
        return false;
    }

    static constexpr double MinimumTrialMicros = 250.0;

    static bool WorthStarting(double serialMicrosPerItem, std::size_t remaining, std::size_t trialItems)
    {
        return serialMicrosPerItem * remaining >= 2000.0
            && serialMicrosPerItem * trialItems >= MinimumTrialMicros;
    }

    static bool WorthContinuing(double serialMicrosPerItem, std::size_t items, double batchMicros)
    {
        return batchMicros < 0.9 * serialMicrosPerItem * items;
    }

    void Record(const void* block, bool backedOff)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto& entry = entries_[block];
        if (backedOff)
        {
            entry.backoff = entry.backoff == 0 ? 1 : std::min<std::uint32_t>(entry.backoff * 2, 64);
            entry.skip = entry.backoff;
        }
        else entry.backoff = 0;
    }

private:
    struct Entry
    {
        std::uint32_t skip = 0;
        std::uint32_t backoff = 0;
    };

    std::mutex mutex_;
    std::unordered_map<const void*, Entry> entries_;
};

}
