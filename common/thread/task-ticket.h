/**
 * @file task-ticket.h
 * @brief Identifies a posted task that can be canceled before dispatch claims it.
 */

#ifndef COMMON_THREAD_TASK_TICKET_H
#define COMMON_THREAD_TASK_TICKET_H

#include "../time/deadline.h"

#include <cstdint>
#include <memory>

namespace XOS::Common {

class TaskQueue;
class SequencedTaskRunner;
class TaskRunner;

namespace Detail {
class TaskReservation;
struct TaskQueueState;
}

/**
 * @brief Copyable cancellation handle for one queued task.
 * @details Operations may run from any thread. A ticket can outlive its queue and does not
 *          keep the callback alive. Destroying a ticket leaves its task scheduled.
 */
class TaskTicket final {
public:

    /**
     * @brief Construct a ticket that identifies no task.
     */
    TaskTicket() noexcept = default;

    /**
     * @brief Check whether a post issued this ticket.
     * @return True for an accepted post, even after dispatch, cancellation or queue destruction.
     */
    [[nodiscard]] explicit operator bool() const noexcept;

    /**
     * @brief Observe whether the task is still available for cancellation.
     * @return True when pending at the time of the check. Use Cancel() to decide a race.
     */
    [[nodiscard]] bool IsPending() const noexcept;

    /**
     * @brief Cancel and remove a pending task.
     * @return True when cancellation removed the callback and released its queue slot.
     *         False when the task was already claimed, discarded or canceled.
     * @details A canceled callback and its captures are destroyed on the calling thread
     *          outside the queue lock before this method returns.
     */
    bool Cancel() const noexcept;

private:

    friend class TaskQueue;
    friend class SequencedTaskRunner;
    friend class TaskRunner;
    friend class Detail::TaskReservation;

    /**
     * @brief Bind a ticket to a task in a queue without retaining that queue.
     * @param state Weakly referenced shared queue state.
     * @param due Monotonic scheduling key.
     * @param sequence Unique positive queue sequence number.
     * @param bucket Task index for its priority and shutdown class.
     */
    TaskTicket(
        const std::shared_ptr<Detail::TaskQueueState>& state,
        Deadline::TimePoint                            due,
        std::uint64_t                                  sequence,
        std::uint8_t                                   bucket) noexcept;

    /**
     * @brief Weak reference that can be locked during cancellation and expiration checks.
     */
    std::weak_ptr<Detail::TaskQueueState> state_;

    // The bucket and key identify the task without retaining its storage.

    /**
     * @brief Monotonic deadline used in the queued task's lookup key.
     */
    Deadline::TimePoint due_{};

    /**
     * @brief Order component that distinguishes submissions sharing the same deadline.
     */
    std::uint64_t sequence_ = 0;

    /**
     * @brief Priority and shutdown-policy index for the queued callback.
     */
    std::uint8_t bucket_ = 0;
};

}  // namespace XOS::Common

#endif  // COMMON_THREAD_TASK_TICKET_H
