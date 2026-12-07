/**
 * @file task-queue-bucket.h
 * @brief Groups work by priority and eligibility during shutdown.
 */

#ifndef COMMON_THREAD_TASK_QUEUE_BUCKET_H
#define COMMON_THREAD_TASK_QUEUE_BUCKET_H

#include "task-queue.h"

#include <map>

namespace XOS::Common::Detail {

/**
 * @brief Work sharing a priority and shutdown eligibility, guarded by the parent queue mutex.
 */
struct TaskQueueBucket {
    /**
     * @brief Deadline and unique queue insertion number.
     */
    using Key = std::pair<TaskQueue::TimePoint, std::uint64_t>;

    /**
     * @brief First pending task of each idle sequence, retained by its pending callback.
     */
    using ReadySequences = std::map<Key, TaskSequenceState*>;

    /**
     * @brief Pending standalone callback and its complete shutdown policy.
     */
    using PlainTask = std::pair<TaskQueue::Task, TaskShutdownBehavior>;

    /**
     * @brief Map type shared by ready, delayed and unpublished plain tasks.
     */
    using PlainTasks = std::map<Key, PlainTask>;

    /**
     * @brief Pending callback and the sequence it keeps alive until dispatch or removal.
     */
    using SequencedTask = std::pair<TaskQueue::Task, std::shared_ptr<TaskSequenceState>>;

    /**
     * @brief Map type shared by scheduled and unpublished sequenced tasks.
     */
    using SequencedTasks = std::map<Key, SequencedTask>;

    // Ordinary tasks, all sequence tasks, and the dispatchable subset of sequence tasks.
    PlainTasks     tasks_;
    SequencedTasks sequenced_tasks_;
    ReadySequences ready_sequences_;
};

}  // namespace XOS::Common::Detail

#endif  // COMMON_THREAD_TASK_QUEUE_BUCKET_H
