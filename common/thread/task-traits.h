/**
 * @file task-traits.h
 * @brief Describes a task's scheduling priority and worker requirements.
 */

#ifndef COMMON_THREAD_TASK_TRAITS_H
#define COMMON_THREAD_TASK_TRAITS_H

#include <cstdint>

namespace XOS::Common {

/**
 * @brief Relative dispatch priority among ready tasks in the same worker group.
 */
enum class TaskPriority : std::uint8_t {
    /**
     * @brief Background work whose completion is not immediately visible.
     */
    BEST_EFFORT,
    /**
     * @brief Work that affects a user-visible result.
     */
    USER_VISIBLE,
    /**
     * @brief Work needed to unblock an active user operation.
     */
    USER_BLOCKING,
};

/**
 * @brief Controls which work must finish when the runner shuts down.
 */
enum class TaskShutdownBehavior : std::uint8_t {
    /**
     * @brief Discard pending work and allow work already claimed to continue independently.
     */
    CONTINUE_ON_SHUTDOWN,
    /**
     * @brief Discard pending work and wait for work already claimed to finish.
     */
    SKIP_ON_SHUTDOWN,
    /**
     * @brief Drain work ready at the shutdown cutoff and wait for work already claimed.
     * @details Tasks scheduled beyond the cutoff are discarded.
     */
    BLOCK_SHUTDOWN,
};

/**
 * @brief Scheduling requirements for a task or an entire logical sequence.
 */
struct TaskTraits {
    /**
     * @brief Priority used when competing with other ready work in the group.
     */
    TaskPriority priority_ = TaskPriority::USER_VISIBLE;

    /**
     * @brief Route work that can block to separately configured workers.
     */
    bool may_block_ = false;

    /**
     * @brief Controls eligibility and waiting after the runner closes.
     */
    TaskShutdownBehavior shutdown_behavior_ = TaskShutdownBehavior::BLOCK_SHUTDOWN;
};

}  // namespace XOS::Common

#endif  // COMMON_THREAD_TASK_TRAITS_H
