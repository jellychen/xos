/**
 * @file waitable-event-watcher.cc
 * @brief Connects one event's wait list to a reserved sequence task.
 */

#include "waitable-event-watcher.h"
#include "task-reservation.h"
#include "waitable-event-lifetime.h"
#include "waitable-event-registration.h"

#include <utility>

namespace XOS::Common {
namespace Detail {

/**
 * @brief Owns one event registration and the right to publish or cancel its queued task.
 */
class WaitableEventWatch final {
public:

    /**
     * @brief Take the destination reservation without linking into the event yet.
     * @param reservation Accepted task to make ready when the event signals.
     */
    explicit WaitableEventWatch(TaskReservation reservation) noexcept
        : reservation_(std::move(reservation)), registration_{nullptr, this, 0, &Deliver} {
    }

    /**
     * @brief Unlink first, then cancel the queued task outside event and lifetime locks.
     */
    ~WaitableEventWatch() {
        if (lifetime_) {
            const std::lock_guard lifetimeLock(lifetime_->mutex_);
            if (auto* event = lifetime_->event_) {
                const std::lock_guard eventLock(event->mutex_);
                event->RemoveLocked(registration_);
            }
        }
        // No future signal can access the reservation or ticket. Releasing either can run
        // user capture destructors that reenter the queue or event.
        ticket_.Cancel();
    }

    /**
     * @brief Acquire a pending signal or join the event's FIFO list.
     * @param event Live event that may already have a stored signal.
     * @return True if watching began or the callback was successfully scheduled immediately.
     */
    [[nodiscard]] bool Attach(WaitableEvent& event) {
        const std::lock_guard lock(event.mutex_);
        if (!event.watch_lifetime_) {
            event.watch_lifetime_ = std::make_shared<WaitableEventLifetime>(event);
        }
        lifetime_ = event.watch_lifetime_;
        if (!event.signaled_) {
            event.EnqueueLocked(registration_);
            return true;
        }

        // An auto-reset signal remains pending if the queue was closed after reservation.
        if (!Deliver(this, 0)) {
            return false;
        }
        static_cast<void>(event.TakeSignalLocked());
        return true;
    }

    /**
     * @brief Determine whether a signal or scheduled callback is still outstanding.
     * @return True while this registration can accept a signal or its posted task is pending.
     */
    [[nodiscard]] bool IsPending() const noexcept {
        const std::lock_guard        lifetimeLock(lifetime_->mutex_);
        std::unique_lock<std::mutex> eventLock;
        if (auto* event = lifetime_->event_) {
            eventLock = std::unique_lock(event->mutex_);
        }
        return reservation_.IsPending() || ticket_.IsPending();
    }

private:

    /**
     * @brief Publish the reserved callback from the event's signal path.
     * @param context Asynchronous watch that owns the reservation.
     * @param index Source index, unused for a single-event watch.
     * @return True only when the receiving queue accepted delivery.
     */
    [[nodiscard]] static bool Deliver(void* context, [[maybe_unused]] std::size_t index) noexcept {
        auto& watch   = *static_cast<WaitableEventWatch*>(context);
        watch.ticket_ = watch.reservation_.Publish();
        return static_cast<bool>(watch.ticket_);
    }

    // Weak queue handles and the intrusive entry are accessed by Signal under the event lock.

    /**
     * @brief Preallocated callback slot held while waiting for the signal.
     */
    TaskReservation reservation_;

    /**
     * @brief Intrusive event registration unlinked when waiting ends.
     */
    WaitableEventRegistration registration_;

    /**
     * @brief Cancellation ticket for the callback after publication to the sequence.
     */
    TaskTicket ticket_;

    /**
     * @brief Retained after event destruction to make detaching independent of its lifetime.
     */
    std::shared_ptr<WaitableEventLifetime> lifetime_;
};

}  // namespace Detail

/**
 * @brief Initialize an empty watcher.
 */
WaitableEventWatcher::WaitableEventWatcher() noexcept = default;

/**
 * @brief Stop monitoring and cancel any unclaimed delivery.
 */
WaitableEventWatcher::~WaitableEventWatcher() {
    StopWatching();
}

/**
 * @brief Reserve a delivery task before registering with the event.
 * @param event Live event that will supply the signal.
 * @param callback User callback transferred into the queue.
 * @param runner Sequence that will run the callback.
 * @return Success or the registration or reservation error.
 */
Result<void, std::errc> WaitableEventWatcher::StartWatching(
    WaitableEvent&             event,
    EventCallback              callback,
    const SequencedTaskRunner& runner) {
    using StartResult = Result<void, std::errc>;
    if (!callback) {
        return StartResult::Failure(std::errc::invalid_argument);
    }
    if (watch_ && watch_->IsPending()) {
        return StartResult::Failure(std::errc::operation_in_progress);
    }

    SequencedTaskRunner::Task task([event = &event, callback = std::move(callback)]() mutable {
        std::move(callback).Run(event);
    });
    auto                      reserved = Detail::TaskReservation::Reserve(runner, std::move(task));
    if (!reserved) {
        return StartResult::Failure(reserved.GetError());
    }
    auto watch = std::make_unique<Detail::WaitableEventWatch>(std::move(reserved).GetValue());
    if (!watch->Attach(event)) {
        return StartResult::Failure(std::errc::operation_canceled);
    }

    // Install the new watch before releasing old state that could discard user captures.
    watch_.swap(watch);
    return StartResult::Success();
}

/**
 * @brief Detach the current registration and cancel its task outside watcher ownership.
 */
void WaitableEventWatcher::StopWatching() noexcept {
    auto watch = std::move(watch_);
}

}  // namespace XOS::Common
