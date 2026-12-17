/**
 * @file parallel.cc
 * @brief Shares a bounded number of worker threads across kernel operations.
 */

#include "parallel.h"

#include <deque>
#include <thread>
#include <vector>

namespace XOS::TS::Base {
#ifndef TS_SERIAL
namespace {
thread_local bool isWorker = false;

/**
 * @brief Keeps workers alive between batches and drains accepted work at shutdown.
 */
class WorkerPool final {
public:

    /**
     * @brief Initializes the worker pool from the supplied parameters.
     * @param count Number of entries to process.
     */
    explicit WorkerPool(int count) {
        workers_.reserve(count);
        try {
            for (int i = 0; i < count; ++i) {
                workers_.emplace_back([this] { Serve(); });
            }
        } catch (...) {
            Close();
            throw;
        }
    }

    /**
     * @brief Releases the resources held by this worker pool.
     */
    ~WorkerPool() {
        Close();
    }

    /**
     * @brief Appends the supplied value to the active collection.
     * @param task Callable to run.
     */
    void Push(std::function<void()> task) {
        {
            std::lock_guard lock(mutex_);
            jobs_.push_back(std::move(task));
        }
        ready_.notify_one();
    }

private:

    /**
     * @brief Stops new submissions and wakes workers waiting for tasks.
     */
    void Close() {
        {
            std::lock_guard lock(mutex_);
            closing_ = true;
        }
        ready_.notify_all();
        for (auto& worker : workers_) {
            worker.join();
        }
    }

    /**
     * @brief Performs the serve step for geometry.
     */
    void Serve() {
        isWorker = true;
        for (;;) {
            std::function<void()> job;
            {
                std::unique_lock lock(mutex_);
                ready_.wait(lock, [this] { return closing_ || !jobs_.empty(); });
                if (jobs_.empty()) {
                    return;
                }
                job = std::move(jobs_.front());
                jobs_.pop_front();
            }
            job();
        }
    }

    /**
     * @brief Mutex.
     */
    std::mutex mutex_;

    /**
     * @brief Ready.
     */
    std::condition_variable ready_;

    /**
     * @brief Jobs.
     */
    std::deque<std::function<void()>> jobs_;

    /**
     * @brief Workers in storage order.
     */
    std::vector<std::thread> workers_;

    /**
     * @brief Flag controlling closing.
     */
    bool closing_ = false;
};
}
#endif

/**
 * @brief Retrieves the concurrency of the geometry.
 * @return Concurrency.
 */
int Concurrency() noexcept {
#ifdef TS_SERIAL
    return 1;
#else
    static const int kCount = std::max(1u, std::thread::hardware_concurrency());
    return isWorker ? 1 : kCount;
#endif
}

/**
 * @brief Schedules the callable for execution by the shared worker queue.
 * @param task Callable to run.
 */
void SubmitTask(std::function<void()> task) {
    if (!task) {
        return;
    }
#ifndef TS_SERIAL
    if (Concurrency() > 1) {
        static WorkerPool pool(Concurrency());
        pool.Push(std::move(task));
        return;
    }
#endif
    task();
}

/**
 * @brief Releases the resources held by this task group.
 */
TaskGroup::~TaskGroup() {
    Join();
}

/**
 * @brief Completes pending work and updates the shared completion state.
 * @param error Error.
 */
void TaskGroup::Finish(std::exception_ptr error) {
    std::lock_guard lock(mutex_);
    if (error && !failure_) {
        failure_ = error;
    }
    if (--pending_ == 0) {
        idle_.notify_all();
    }
}

/**
 * @brief Executes the requested operation.
 * @param task Callable to run.
 */
void TaskGroup::Run(std::function<void()> task) {
    if (!task) {
        return;
    }
    {
        std::lock_guard lock(mutex_);
        ++pending_;
    }
    try {
        SubmitTask([this, job = std::move(task)]() mutable {
            std::exception_ptr error;
            try {
                job();
            } catch (...) {
                error = std::current_exception();
            }
            job = {};
            Finish(error);
        });
    } catch (...) {
        Finish(nullptr);
        throw;
    }
}

/**
 * @brief Waits for the associated work to finish.
 * @return Computed exception ptr.
 */
std::exception_ptr TaskGroup::Join() {
    std::unique_lock lock(mutex_);
    idle_.wait(lock, [this] { return pending_ == 0; });
    return std::exchange(failure_, {});
}

/**
 * @brief Waits for outstanding work to complete.
 */
void TaskGroup::Wait() {
    if (auto error = Join()) {
        std::rethrow_exception(error);
    }
}
}
