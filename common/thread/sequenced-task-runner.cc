/**
 * @file sequenced-task-runner.cc
 * @brief Connects a serial sequence handle to a shared task queue.
 */

#include "sequenced-task-runner.h"
#include "sequence-token.h"
#include "task-sequence-state.h"

#include <utility>

namespace XOS::Common {

/**
 * @brief Allocate an independent logical sequence and borrow the pool's work queue.
 * @param queue Queue associated with this sequence.
 * @param traits Fixed scheduling policy assigned to the sequence and its callbacks.
 * @throws std::bad_alloc If sequence state cannot be allocated.
 */
SequencedTaskRunner::SequencedTaskRunner(
    const std::shared_ptr<Detail::TaskQueueState>& queue,
    TaskTraits                                     traits)
    : queue_(queue), sequence_(std::make_shared<Detail::TaskSequenceState>(traits)) {
}

/**
 * @brief Create a lightweight posting handle for an existing owner-thread loop.
 * @param queue Receiving queue borrowed by the handle.
 * @param owningThread Lifetime token of the thread that drives the receiving loop.
 */
SequencedTaskRunner::SequencedTaskRunner(
    const std::shared_ptr<Detail::TaskQueueState>& queue,
    std::uint64_t                                  owningThread) noexcept
    : queue_(queue), owning_thread_(owningThread) {
}

/**
 * @brief Post a callback with immediate eligibility.
 * @param task Work transferred only on acceptance.
 * @return True when queued.
 * @throws std::bad_alloc If queuing fails to allocate index storage.
 */
bool SequencedTaskRunner::TryPost(Task&& task) const {
    return static_cast<bool>(Post(std::move(task), std::nullopt, nullptr));
}

/**
 * @brief Post a callback at a monotonic deadline.
 * @param task Work transferred only on acceptance.
 * @param due Earliest execution time.
 * @return True when queued.
 * @throws std::bad_alloc If queuing fails to allocate index storage.
 */
bool SequencedTaskRunner::TryPostAt(Task&& task, Deadline::TimePoint due) const {
    return static_cast<bool>(Post(std::move(task), due, nullptr));
}

/**
 * @brief Accept immediately eligible work with cancellation.
 * @param task Work transferred only on acceptance.
 * @return Ticket for an accepted task or an empty value.
 * @throws std::bad_alloc If queuing fails to allocate index storage.
 */
TaskTicket SequencedTaskRunner::TryPostCancelable(Task&& task) const {
    TaskTicket ticket;
    static_cast<void>(Post(std::move(task), std::nullopt, &ticket));
    return ticket;
}

/**
 * @brief Accept delayed work with cancellation.
 * @param task Work transferred only on acceptance.
 * @param due Earliest execution time.
 * @return Ticket for an accepted task or an empty value.
 * @throws std::bad_alloc If queuing fails to allocate index storage.
 */
TaskTicket SequencedTaskRunner::TryPostCancelableAt(Task&& task, Deadline::TimePoint due) const {
    TaskTicket ticket;
    static_cast<void>(Post(std::move(task), due, &ticket));
    return ticket;
}

/**
 * @brief Compare this sequence with the callback currently held by the worker.
 * @return True when executing this logical sequence.
 */
bool SequencedTaskRunner::RunsTasksInCurrentSequence() const noexcept {
    if (sequence_) {
        return Detail::TaskSequenceState::current_ == sequence_.get();
    }
    return !queue_.expired() && owning_thread_ == Detail::CurrentThreadToken();
}

/**
 * @brief Hold the queue through posting without extending the worker pool lifetime.
 * @param task Work transferred only on acceptance.
 * @param due Earliest execution time, or empty to use acceptance time.
 * @param ticket Optional destination for a cancellation ticket.
 * @return Success or the reason the queue rejected the task.
 * @throws std::bad_alloc If queuing fails to allocate index storage.
 */
Result<void, std::errc> SequencedTaskRunner::Post(
    Task&&                             task,
    std::optional<Deadline::TimePoint> due,
    TaskTicket*                        ticket) const {
    using PostResult = Result<void, std::errc>;
    const auto queue = queue_.lock();
    if (!queue) {
        return PostResult::Failure(std::errc::operation_canceled);
    }

    const auto traits = sequence_ ? sequence_->traits_ : TaskTraits{};
    const auto result = TaskQueue::PostAt(queue, std::move(task), due, traits, sequence_);
    if (!result) {
        return PostResult::Failure(result.GetError());
    }
    if (ticket) {
        const auto& [deadline, id] = result.GetValue();
        *ticket = TaskTicket(queue, deadline, id, Detail::TaskQueueState::BucketFor(traits));
    }
    return PostResult::Success();
}

}  // namespace XOS::Common
