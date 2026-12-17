/**
 * @file parallel.h
 * @brief Schedules independent geometry jobs with a serial build option.
 */

#ifndef TS_BASE_PARALLEL_PARALLEL_H
#define TS_BASE_PARALLEL_PARALLEL_H

#include <algorithm>
#include <condition_variable>
#include <cstddef>
#include <exception>
#include <functional>
#include <mutex>
#include <utility>

namespace XOS::TS::Base {

/**
 * @brief Reports the number of workers available to a new batch.
 * @return One inside a worker or in a serial build.
 */
[[nodiscard]] int Concurrency() noexcept;

/**
 * @brief Transfers a job to the worker queue. Nested jobs run inline.
 * @param task Callable owning its captures until completion.
 */
void SubmitTask(std::function<void()> task);

/**
 * @brief Tracks the jobs in one batch. Destruction joins without throwing.
 */
class TaskGroup final {
public:

    /**
     * @brief Initializes the task group with its default state.
     */
    TaskGroup() = default;

    /**
     * @brief Initializes the task group with its default state.
     */
    TaskGroup(const TaskGroup&) = delete;

    /**
     * @brief Assigns the supplied state to this instance.
     * @return Reference to the updated instance.
     */
    TaskGroup& operator=(const TaskGroup&) = delete;

    /**
     * @brief Releases the resources held by this task group.
     */
    ~TaskGroup();

    /**
     * @brief Starts a task whose borrowed data must survive the next Wait.
     * @param task Work owned by the group until completion.
     */
    void Run(std::function<void()> task);

    /**
     * @brief Joins every outstanding job before rethrowing the first error.
     */
    void Wait();

private:

    /**
     * @brief Waits for the associated work to finish.
     * @return Computed exception ptr.
     */
    std::exception_ptr Join();

    /**
     * @brief Completes pending work and updates the shared completion state.
     * @param error Error.
     */
    void Finish(std::exception_ptr error);

    /**
     * @brief Mutex.
     */
    std::mutex mutex_;

    /**
     * @brief Idle.
     */
    std::condition_variable idle_;

    /**
     * @brief Pending.
     */
    size_t pending_ = 0;

    /**
     * @brief Failure.
     */
    std::exception_ptr failure_;
};

/**
 * @brief Partitions independent indices into contiguous ranges.
 * @param count Exclusive upper bound, starting at zero.
 * @param grain Minimum desired number of indices per worker.
 * @param function Per-index operation copied once per range.
 */
template <class Function>
void ParallelFor(size_t count, size_t grain, Function function) {
#ifdef TS_SERIAL
    /*
     * Compile the range loop without scheduling code even when a caller explicitly
     * requests workers at runtime or supplies a grain size of one.
     */
    static_cast<void>(grain);
    for (size_t index = 0; index < count; ++index) {
        function(index);
    }
#else
    const size_t workers = std::min<size_t>(Concurrency(), count / std::max<size_t>(grain, 1));
    if (workers < 2) {
        for (size_t index = 0; index < count; ++index) {
            function(index);
        }

        return;
    }

    TaskGroup    tasks;
    const size_t step  = count / workers;
    const size_t extra = count % workers;
    size_t       begin = 0;
    for (size_t i = 0; i < workers; ++i) {
        const size_t end = begin + step + (i < extra);
        tasks.Run([begin, end, function]() mutable {
            for (size_t index = begin; index < end; ++index) {
                function(index);
            }
        });
        begin = end;
    }
    tasks.Wait();
#endif
}
}

#endif
