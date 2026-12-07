/**
 * @file task-runner-options.h
 * @brief Defines the limits for a task runner's worker groups.
 */

#ifndef COMMON_THREAD_TASK_RUNNER_OPTIONS_H
#define COMMON_THREAD_TASK_RUNNER_OPTIONS_H

#include "../time/deadline.h"

#include <cstddef>

namespace XOS::Common {

/**
 * @brief Per-group thread counts and pending work limits.
 */
struct TaskRunnerOptions {
    /**
     * @brief Positive number of workers for ordinary tasks.
     */
    std::size_t workers_ = 1;

    /**
     * @brief Positive limit for pending ordinary tasks, including delayed tasks.
     */
    std::size_t capacity_ = 1024;

    /**
     * @brief Worker count for potentially blocking tasks, or zero to disable the group.
     */
    std::size_t blocking_workers_ = 0;

    /**
     * @brief Pending limit for the blocking group. Must be zero when the group is disabled.
     */
    std::size_t blocking_capacity_ = 0;

    /**
     * @brief Maximum supplementary workers for ordinary tasks. Zero disables compensation.
     */
    std::size_t compensation_workers_ = 0;

    /**
     * @brief Maximum supplementary workers in the independent blocking group.
     */
    std::size_t blocking_compensation_workers_ = 0;

    /**
     * @brief Nonnegative grace period before MAY_BLOCK occupies a compensation slot.
     */
    Deadline::Duration may_block_threshold_ = std::chrono::milliseconds(10);
};

}  // namespace XOS::Common

#endif  // COMMON_THREAD_TASK_RUNNER_OPTIONS_H
