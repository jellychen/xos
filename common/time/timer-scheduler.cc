/**
 * @file timer-scheduler.cc
 * @brief Manages timer registration without retaining the owner loop.
 */

#include "timer-scheduler.h"
#include "../diagnostics/check.h"
#include "../thread/event-looper.h"
#include "../thread/sequence-token.h"
#include "../thread/run-loop.h"

#include <utility>

namespace XOS::Common::Detail {

/**
 * @brief Record the queue and thread without retaining the loop.
 * @param loop Loop on the calling thread.
 * @param repeating Whether the timer requires a positive delay.
 */
TimerScheduler::TimerScheduler(RunLoop& loop, bool repeating) noexcept
    : TimerScheduler(loop.GetTaskRunner(), repeating) {
}

/**
 * @brief Borrow the native loop's task queue.
 * @param loop Native event loop on the calling thread.
 * @param repeating Whether the timer requires a positive delay.
 */
TimerScheduler::TimerScheduler(EventLooper& loop, bool repeating) noexcept
    : TimerScheduler(loop.GetTaskRunner(), repeating) {
}

/**
 * @brief Record the thread and weak queue shared with the posting handle.
 * @param runner Handle to an owner-thread dispatch queue.
 * @param repeating Whether the timer requires a positive delay.
 */
TimerScheduler::TimerScheduler(const SequencedTaskRunner& runner, bool repeating) noexcept
    : queue_(runner.queue_), owning_thread_(runner.owning_thread_), repeating_(repeating) {
    CheckThread();
}

/**
 * @brief Reject reentrant scheduling before canceling the pending callback.
 */
TimerScheduler::~TimerScheduler() {
    CheckThread();
    queue_.reset();
    Stop();
}

/**
 * @brief Enforce the timer's owner-thread contract.
 */
void TimerScheduler::CheckThread() const noexcept {
    CHECK(owning_thread_ == CurrentThreadToken());
}

/**
 * @brief Change the registration and publish timer fields before releasing the old callback.
 * @param delay Relative delay on the loop's clock.
 * @param replacement A replacement callback, or null to preserve it.
 * @return Success or the scheduling error.
 * @throws std::bad_alloc If the queue cannot allocate an entry.
 */
Result<void, std::errc> TimerScheduler::Schedule(
    Deadline::Duration    delay,
    OnceCallback<void()>* replacement) {
    using ScheduleResult = Result<void, std::errc>;
    CheckThread();
    if (replacement && !*replacement) {
        last_schedule_error_ = std::errc::invalid_argument;
        return ScheduleResult::Failure(last_schedule_error_);
    }
    const auto queue = queue_.lock();
    if (!queue) {
        last_schedule_error_ = std::errc::operation_canceled;
        return ScheduleResult::Failure(last_schedule_error_);
    }

    OnceCallback<void()> retired;
    last_schedule_error_ =
        TaskQueue::ArmTimer(queue, delay, repeating_, replacement, ticket_, retired);
    if (last_schedule_error_ != std::errc{}) {
        return ScheduleResult::Failure(last_schedule_error_);
    }
    delay_ = delay;
    return ScheduleResult::Success();
}

/**
 * @brief Postpone a pending invocation by the previously accepted delay.
 * @return Success or a queue error.
 */
Result<void, std::errc> TimerScheduler::Reset() {
    CheckThread();
    return Schedule(delay_, nullptr);
}

/**
 * @brief Cancel after detaching the ticket so capture destruction may reenter safely.
 */
void TimerScheduler::Stop() noexcept {
    CheckThread();
    auto ticket = std::exchange(ticket_, {});
    ticket.Cancel();
}

/**
 * @brief Query the queue's registration status on the owner thread.
 * @return True for an unclaimed invocation which can still run.
 */
bool TimerScheduler::IsRunning() const noexcept {
    CheckThread();
    return ticket_.IsPending();
}

/**
 * @brief Return the last status from an explicit or automatic schedule.
 * @return Empty status or a scheduling error.
 */
std::errc TimerScheduler::LastScheduleError() const noexcept {
    CheckThread();
    return last_schedule_error_;
}

/**
 * @brief Allow a failed callback allocation to be reported by the same status query.
 * @param error Error for the attempted schedule.
 */
void TimerScheduler::SetScheduleError(std::errc error) noexcept {
    CheckThread();
    last_schedule_error_ = error;
}

}  // namespace XOS::Common::Detail
