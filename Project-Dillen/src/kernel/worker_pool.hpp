#pragma once

#include <cstddef>
#include <functional>
#include <memory>

namespace dillen::kernel {

// A bounded pool of worker threads for work whose result must not depend on
// which thread runs it or in what order the threads finish.
//
// ParallelFor hands out indices; the caller keeps one result slot per index
// and combines the slots in index order afterwards, so the thread count never
// reaches authoritative output (memo section 4.7). Nothing here commits,
// allocates identities or advances an RNG.
//
// A ParallelFor issued from inside one of the pool's tasks runs serially on
// that thread: fanning out again would wait on the threads already busy with
// the outer call.
class WorkerPool
{
public:
    // `threads` counts the calling thread, which also runs tasks. One means
    // every call runs serially on the caller and no thread is started.
    explicit WorkerPool(std::size_t threads);
    ~WorkerPool();

    WorkerPool(const WorkerPool&) = delete;
    WorkerPool& operator=(const WorkerPool&) = delete;

    std::size_t Threads() const noexcept;

    // Runs task(index) for every index in [0, count) and returns once all of
    // them have finished. If tasks throw, the exception of the lowest index
    // is rethrown after every task has stopped.
    void ParallelFor(std::size_t count, const std::function<void(std::size_t)>& task) const;

    // Runs `main` on the calling thread while helper(index) runs once for
    // every index in [0, Threads() - 1) on the pool's other threads, and
    // returns when `main` and every helper have returned. Helpers decide
    // when to return -- typically once `main` tells them it is done; one not
    // yet started when `main` returns runs on the caller then. While `main`
    // runs the caller counts as inside a task, so a ParallelFor it issues
    // runs serially on it. An exception from `main` is rethrown once every
    // helper has returned; otherwise the lowest-index helper's is. With one
    // thread, or from inside a task, only `main` runs.
    void RunAlongside(const std::function<void(std::size_t)>& helper,
        const std::function<void()>& main) const;

    // True on a thread that is currently running one of this process's pool
    // tasks, including the caller while it helps.
    static bool InsideTask() noexcept;

    // The machine's hardware concurrency, at least one and at most 64.
    static std::size_t DefaultThreads() noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}
