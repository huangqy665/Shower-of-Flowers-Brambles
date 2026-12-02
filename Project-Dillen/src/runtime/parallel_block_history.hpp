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

    // One parallel execution. `work` estimates what it would have taken in
    // place: the time each chunk's iterations took, in order, wherever they
    // ran. It wasted effort when more than a quarter of its chunks had to run
    // again in order, when it took at least nine tenths of `work`, or when it
    // was over within two milliseconds, too little for the threads to save
    // anything. Any of these backs the block off for twice as many executions
    // as last time, up to 64, before it is tried again.
    void Record(const void* block, std::size_t chunks, std::size_t serialChunks,
        std::int64_t wallMicroseconds, std::int64_t workMicroseconds)
    {
        if (chunks == 0) return;
        std::lock_guard<std::mutex> lock(mutex_);
        auto& entry = entries_[block];
        const bool conflicted = serialChunks * 4 > chunks;
        const bool slow = wallMicroseconds * 10 >= workMicroseconds * 9;
        const bool tiny = wallMicroseconds < 2000;
        if (conflicted || slow || tiny)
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
