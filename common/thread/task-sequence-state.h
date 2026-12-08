/**
 * @file task-sequence-state.h
 * @brief Tracks one serial sequence's pending keys and reusable scheduling node.
 */

#ifndef COMMON_THREAD_TASK_SEQUENCE_STATE_H
#define COMMON_THREAD_TASK_SEQUENCE_STATE_H

#include "sequence-token.h"
#include "task-queue-state.h"

#include <set>

namespace XOS::Common::Detail {

/**
 * @brief Holds the scheduling state for one sequence of callbacks.
 * @details The associated TaskQueueState mutex protects this state after construction.
 */
struct TaskSequenceState {
    /**
     * @brief Reserve a node that can move in and out of the queue's ready sequence index.
     * @param traits Fixed scheduling policy across the lifetime of the sequence.
     * @throws std::bad_alloc If allocating the node fails.
     */
    explicit TaskSequenceState(TaskTraits traits) : traits_(traits) {
        TaskQueueState::ReadySequences reservation;
        reserved_node_ =
            reservation.extract(reservation.emplace(TaskQueueState::Key{}, this).first);
    }

    /**
     * @brief Shared scheduling policy for the entire sequence.
     */
    const TaskTraits traits_;

    /**
     * @brief Stable identity retained across dispatch on different workers.
     */
    const std::uint64_t token_ = AllocateSequenceToken();

    // Each pending key also has an owned callback in the parent queue's sequenced task map.

    /**
     * @brief Queued task keys in the order considered for sequence dispatch.
     */
    std::set<TaskQueueState::Key> pending_;

    /**
     * @brief Whether one callback from the sequence has already been claimed.
     */
    bool running_ = false;

    // The node is either reserved here or owned by the queue at ready_position_.

    /**
     * @brief Detached ready-index node available for publication without allocating.
     */
    TaskQueueState::ReadySequences::node_type reserved_node_;

    /**
     * @brief Current ready-index position when the sequence is eligible for dispatch.
     */
    std::optional<TaskQueueState::ReadySequences::iterator> ready_position_;

    /**
     * @brief Sequence whose callback and captures are currently executing on this thread.
     */
    inline static thread_local const TaskSequenceState* current_ = nullptr;
};

}  // namespace XOS::Common::Detail

#endif  // COMMON_THREAD_TASK_SEQUENCE_STATE_H
