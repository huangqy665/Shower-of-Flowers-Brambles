#include "worker_pool.hpp"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <exception>
#include <limits>
#include <mutex>
#include <thread>
#include <vector>

namespace dillen::kernel {

namespace {

thread_local bool insideTask = false;

struct TaskScope
{
    bool previous;
    TaskScope() : previous(insideTask) { insideTask = true; }
    ~TaskScope() { insideTask = previous; }
    TaskScope(const TaskScope&) = delete;
    TaskScope& operator=(const TaskScope&) = delete;
};

struct Job
{
    std::size_t count = 0;
    const std::function<void(std::size_t)>* task = nullptr;
    std::atomic<std::size_t> next{0};
    std::atomic<std::size_t> finished{0};
    std::mutex errorMutex;
    std::exception_ptr error;
    std::size_t errorIndex = std::numeric_limits<std::size_t>::max();
};

// Takes indices until none remain. Every index runs even after one throws, so
// which exception is reported does not depend on timing.
void Drain(Job& job)
{
    TaskScope scope;
    for (;;)
    {
        const std::size_t index = job.next.fetch_add(1, std::memory_order_relaxed);
        if (index >= job.count) break;
        try
        {
            (*job.task)(index);
        }
        catch (...)
        {
            std::lock_guard<std::mutex> lock(job.errorMutex);
            if (index < job.errorIndex)
            {
                job.errorIndex = index;
                job.error = std::current_exception();
            }
        }
        job.finished.fetch_add(1, std::memory_order_acq_rel);
    }
}

}

struct WorkerPool::Impl
{
    explicit Impl(std::size_t requested) : threads(std::max<std::size_t>(1, requested))
    {
        workers.reserve(threads - 1);
        for (std::size_t index = 1; index < threads; ++index)
            workers.emplace_back([this] { Run(); });
    }

    ~Impl()
    {
        {
            std::lock_guard<std::mutex> lock(mutex);
            stopping = true;
        }
        wake.notify_all();
        for (auto& worker : workers) worker.join();
    }

    void Run()
    {
        std::uint64_t seen = 0;
        for (;;)
        {
            Job* job = nullptr;
            {
                std::unique_lock<std::mutex> lock(mutex);
                wake.wait(lock, [&] { return stopping || generation != seen; });
                if (stopping) return;
                seen = generation;
                job = current;
                if (job) ++holders;
            }
            if (!job) continue;
            Drain(*job);
            {
                std::lock_guard<std::mutex> lock(mutex);
                --holders;
            }
            done.notify_all();
        }
    }

    void Execute(std::size_t count, const std::function<void(std::size_t)>& task)
    {
        std::lock_guard<std::mutex> serial(callMutex);
        Job job;
        job.count = count;
        job.task = &task;
        {
            std::lock_guard<std::mutex> lock(mutex);
            current = &job;
            ++generation;
        }
        wake.notify_all();
        Drain(job);
        {
            std::unique_lock<std::mutex> lock(mutex);
            current = nullptr;
            done.wait(lock, [&] {
                return holders == 0 && job.finished.load(std::memory_order_acquire) == count;
            });
        }
        if (job.error) std::rethrow_exception(job.error);
    }

    void Alongside(const std::function<void(std::size_t)>& helper, const std::function<void()>& main)
    {
        std::lock_guard<std::mutex> serial(callMutex);
        Job job;
        job.count = threads - 1;
        job.task = &helper;
        {
            std::lock_guard<std::mutex> lock(mutex);
            current = &job;
            ++generation;
        }
        wake.notify_all();
        std::exception_ptr failure;
        {
            TaskScope scope;
            try
            {
                main();
            }
            catch (...)
            {
                failure = std::current_exception();
            }
        }
        // Helpers no thread has picked up yet: `main` has told them to stop.
        Drain(job);
        {
            std::unique_lock<std::mutex> lock(mutex);
            current = nullptr;
            done.wait(lock, [&] {
                return holders == 0 && job.finished.load(std::memory_order_acquire) == job.count;
            });
        }
        if (failure) std::rethrow_exception(failure);
        if (job.error) std::rethrow_exception(job.error);
    }

    const std::size_t threads;
    std::vector<std::thread> workers;
    std::mutex callMutex;
    std::mutex mutex;
    std::condition_variable wake;
    std::condition_variable done;
    Job* current = nullptr;
    std::uint64_t generation = 0;
    std::size_t holders = 0;
    bool stopping = false;
};

WorkerPool::WorkerPool(std::size_t threads)
    : impl_(std::make_unique<Impl>(threads))
{
}

WorkerPool::~WorkerPool() = default;

std::size_t WorkerPool::Threads() const noexcept
{
    return impl_->threads;
}

void WorkerPool::ParallelFor(std::size_t count, const std::function<void(std::size_t)>& task) const
{
    if (count == 0) return;
    if (count == 1 || impl_->threads == 1 || insideTask)
    {
        Job job;
        job.count = count;
        job.task = &task;
        Drain(job);
        if (job.error) std::rethrow_exception(job.error);
        return;
    }
    impl_->Execute(count, task);
}

void WorkerPool::RunAlongside(const std::function<void(std::size_t)>& helper,
    const std::function<void()>& main) const
{
    if (impl_->threads == 1 || insideTask)
    {
        main();
        return;
    }
    impl_->Alongside(helper, main);
}

bool WorkerPool::InsideTask() noexcept
{
    return insideTask;
}

std::size_t WorkerPool::DefaultThreads() noexcept
{
    const unsigned int hardware = std::thread::hardware_concurrency();
    return std::clamp<std::size_t>(hardware == 0 ? 1 : hardware, 1, 64);
}

}
