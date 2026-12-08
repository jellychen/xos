/**
 * @file task-reservation.h
 * @brief Owns the right to publish one reserved callback to a task sequence.
 */

#ifndef COMMON_THREAD_TASK_RESERVATION_H
#define COMMON_THREAD_TASK_RESERVATION_H

#include "task-sequence-state.h"
#include "sequenced-task-runner.h"

#include <cstdint>
#include <memory>
#include <system_error>

namespace XOS::Common::Detail {

/**
 * @brief Move-only reservation that releases unpublished work when dropped.
 * @details The queue owns the callback and may discard it on close. A reservation can move
 *          between threads and does not keep its queue alive.
 */
class TaskReservation final {
public:

    /**
     * @brief Reserve capacity and indexing nodes for a callback.
     * @param runner Receiving sequence, called from within that sequence.
     * @param task Callback transferred only on acceptance.
     * @return Active reservation or the reason the task was rejected.
     * @throws std::bad_alloc If queue or sequence index nodes cannot be allocated.
     */
    [[nodiscard]] static Result<TaskReservation, std::errc> Reserve(
        const SequencedTaskRunner&  runner,
        SequencedTaskRunner::Task&& task);

    /**
     * @brief Transfer responsibility for publishing or dropping a task.
     * @param other Reservation to disarm.
     */
    TaskReservation(TaskReservation&& other) noexcept;

    /**
     * @brief Release the reserved task if it has not been published.
     */
    ~TaskReservation();

    /**
     * @brief Check whether the queue still holds the unpublished task and permits publication.
     * @return True when the reservation remains active.
     */
    [[nodiscard]] bool IsPending() const noexcept;

    /**
     * @brief Make the reserved task ready without allocating.
     * @return Its cancellation ticket, or an empty ticket if the queue has closed.
     */
    [[nodiscard]] TaskTicket Publish() noexcept;

private:

    /**
     * @brief Bind a reserved key and optional sequence index node to a queue.
     * @param state Receiving queue.
     * @param id Unique reservation identifier.
     * @param sequenceKey Detached node for the logical sequence's eventual pending key.
     */
    TaskReservation(
        const std::shared_ptr<TaskQueueState>&           state,
        std::uint64_t                                    id,
        decltype(TaskSequenceState::pending_)::node_type sequenceKey) noexcept;

    // The queue owns the callback. Zero denotes a moved-from or published reservation.

    /**
     * @brief Weak queue reference used to publish or release the reserved callback.
     */
    std::weak_ptr<TaskQueueState> state_;

    /**
     * @brief Unpublished reservation identifier, distinct from a dispatch order key.
     */
    std::uint64_t id_;

    /**
     * @brief Preallocated sequence key, present only for pooled sequences.
     */
    decltype(TaskSequenceState::pending_)::node_type sequence_key_;
};

}  // namespace XOS::Common::Detail

#endif  // COMMON_THREAD_TASK_RESERVATION_H
