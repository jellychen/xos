/**
 * @file async-task-container.h
 * @brief Submits geometry tasks and retains batch completion state until the caller joins.
 */

#ifndef TS_BASE_PARALLEL_ASYNC_TASK_CONTAINER_H
#define TS_BASE_PARALLEL_ASYNC_TASK_CONTAINER_H

#include "base/containers/noncopyable.h"
#include "parallel.h"

#include <memory>
#include <atomic>
#include <exception>
#include <utility>
#include <functional>

namespace XOS::TS::Base {

/**
 * @brief Tracks submitted and completed work with the same public layout in both build modes.
 */
class AsyncTaskContainer final : public Base::Noncopyable {
public:

    /**
     * @brief Initializes the async task container with its default state.
     */
    AsyncTaskContainer();

    /**
     * @brief Releases the resources held by this async task container.
     */
    ~AsyncTaskContainer();

    /**
     * @brief Begins collecting tasks for the next batch.
     */
    void CommitBegin();

    /**
     * @brief Adds a work item to the current batch.
     * @param task Callable to run.
     */
    void CommitTask(std::function<void()> task);

    /**
     * @brief Closes the batch and schedules the collected work.
     */
    void CommitEnd();

    /**
     * @brief Reports the number of all tasks.
     * @return Number of all tasks in the active range.
     */
    size_t AllTasksCount() const;

    /**
     * @brief Reports the number of current finish tasks.
     * @return Number of current finish tasks in the active range.
     */
    size_t CurrentFinishTasksCount();

    /**
     * @brief Tests whether the async task container is all finish.
     * @return True when the async task container is all finish.
     */
    bool IsAllFinish();

    /**
     * @brief Waits for all tasks in the batch and propagates worker failures.
     */
    void WaitAllFinish();

private:

    /**
     * @brief Number of nonempty tasks accepted by this container.
     */
    std::atomic<size_t> all_tasks_count_ = 0;

    /**
     * @brief Opaque task group shared across submissions until their final join.
     */
    struct Bucket;

    /**
     * @brief Shared completion state retained by every pending task.
     */
    std::shared_ptr<Bucket> bucket_;
};

}

#endif
