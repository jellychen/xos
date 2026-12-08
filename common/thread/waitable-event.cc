/**
 * @file waitable-event.cc
 * @brief Implements binary events and waits spanning several events.
 */

#include "waitable-event.h"
#include "waitable-event-lifetime.h"
#include "waitable-event-registration.h"
#include "../diagnostics/check.h"
#include "../functional/scope-exit.h"

#include <algorithm>
#include <array>
#include <condition_variable>
#include <functional>
#include <utility>
#include <vector>

namespace XOS::Common {
namespace Detail {

/**
 * @brief Arbitrates one wait shared by all of its event registrations.
 */
class WaitableEventWaiter final {
public:

    /**
     * @brief Deliver one event to a blocking waiter through an intrusive registration.
     * @param context Borrowed shared waiter for this set of events.
     * @param index Original index of the event that is signaling.
     * @return True if this waiter accepted delivery.
     */
    [[nodiscard]] static bool Deliver(void* context, std::size_t index) {
        auto&                 waiter = *static_cast<WaitableEventWaiter*>(context);
        const std::lock_guard lock(waiter.mutex_);
        if (!waiter.waiting_) {
            return false;
        }
        waiter.winner_  = index;
        waiter.waiting_ = false;
        waiter.ready_.notify_one();
        return true;
    }

    /**
     * @brief Wait for one delivery or close the wait on timeout.
     * @param deadline Optional steady-clock limit.
     * @return Index delivered by the selected event or no value on timeout.
     */
    [[nodiscard]] std::optional<std::size_t> Wait(std::optional<Deadline> deadline) {
        std::unique_lock lock(mutex_);
        const ScopeExit  stop([this]() noexcept { waiting_ = false; });
        const auto       completed = [this] { return !waiting_; };
        if (deadline) {
            ready_.wait_until(lock, deadline->GetTimePoint(), completed);
        } else {
            ready_.wait(lock, completed);
        }
        return winner_;
    }

private:

    // The condition variable and result share a lock, including the decision to stop accepting.

    /**
     * @brief Protects the selected event index and the waiting state.
     */
    std::mutex mutex_;

    /**
     * @brief Notifies the waiting thread after a registration claims the signal.
     */
    std::condition_variable ready_;

    /**
     * @brief Index of the first registration that successfully claims the signal.
     */
    std::optional<std::size_t> winner_;

    /**
     * @brief Whether a registration may still claim this wait.
     */
    bool waiting_ = true;
};

}  // namespace Detail

/**
 * @brief Initialize the reset policy and initial state.
 * @param mode Reset behavior after a successful wait.
 * @param signaled Whether the event initially has a pending signal.
 */
WaitableEvent::WaitableEvent(ResetMode mode, bool signaled) : mode_(mode), signaled_(signaled) {
}

/**
 * @brief Disarm the lifetime token used by outstanding asynchronous watches.
 */
WaitableEvent::~WaitableEvent() {
    if (watch_lifetime_) {
        const std::lock_guard lifetimeLock(watch_lifetime_->mutex_);
        watch_lifetime_->event_ = nullptr;
    }
}

/**
 * @brief Deliver a signal to waiting threads or store it for a later wait.
 */
void WaitableEvent::Signal() {
    const std::lock_guard lock(mutex_);
    if (signaled_) {
        return;
    }

    while (auto* registration = first_waiter_) {
        RemoveLocked(*registration);
        // A multi-event waiter may have already accepted a signal from another event.
        if (registration->deliver_(registration->context_, registration->index_) &&
            mode_ == ResetMode::AUTOMATIC) {
            return;
        }
    }
    signaled_ = true;
}

/**
 * @brief Clear a stored signal.
 */
void WaitableEvent::Reset() {
    const std::lock_guard lock(mutex_);
    signaled_ = false;
}

/**
 * @brief Acquire a stored signal without waiting.
 * @return True if the signal was available.
 */
bool WaitableEvent::IsSignaled() const {
    const std::lock_guard lock(mutex_);
    return TakeSignalLocked();
}

/**
 * @brief Wait with no deadline and consume a signal when required.
 */
void WaitableEvent::Wait() {
    static_cast<void>(WaitImpl(std::nullopt));
}

/**
 * @brief Observe a signal or time out with the same consumption rule as Wait().
 * @param deadline Latest instant to wait for the event.
 * @return True if the signal was acquired.
 */
bool WaitableEvent::WaitUntil(Deadline deadline) {
    return WaitImpl(deadline);
}

/**
 * @brief Wait indefinitely and return the index of the selected event.
 * @param events Nonempty range of non-null events.
 * @return Index of the acquired signal in the original input.
 */
std::size_t WaitableEvent::WaitMany(std::span<WaitableEvent* const> events) {
    return WaitManyImpl(events, std::nullopt).value();
}

/**
 * @brief Wait for any of the events with a steady-clock limit.
 * @param events Nonempty range of non-null events.
 * @param deadline Latest instant to wait for an event.
 * @return Index of the acquired signal or no value on timeout.
 */
std::optional<std::size_t> WaitableEvent::WaitManyUntil(
    std::span<WaitableEvent* const> events,
    Deadline                        deadline) {
    return WaitManyImpl(events, deadline);
}

/**
 * @brief Observe a stored signal and clear it if this event resets automatically.
 * @return True if a stored signal was acquired.
 */
bool WaitableEvent::TakeSignalLocked() const noexcept {
    return mode_ == ResetMode::MANUAL ? signaled_ : std::exchange(signaled_, false);
}

/**
 * @brief Append a registration after the waiters that arrived before it.
 * @param registration Node retained by the waiting call.
 */
void WaitableEvent::EnqueueLocked(Detail::WaitableEventRegistration& registration) noexcept {
    registration.previous_ = last_waiter_;
    if (last_waiter_) {
        last_waiter_->next_ = &registration;
    } else {
        first_waiter_ = &registration;
    }
    last_waiter_ = &registration;
}

/**
 * @brief Remove an entry in constant time while preserving other registrations.
 * @param registration Node that may already have been removed by Signal().
 */
void WaitableEvent::RemoveLocked(Detail::WaitableEventRegistration& registration) noexcept {
    if (registration.previous_) {
        registration.previous_->next_ = registration.next_;
    } else if (first_waiter_ == &registration) {
        first_waiter_ = registration.next_;
    } else {
        return;
    }
    if (registration.next_) {
        registration.next_->previous_ = registration.previous_;
    } else {
        last_waiter_ = registration.previous_;
    }
    registration.previous_ = nullptr;
    registration.next_     = nullptr;
}

/**
 * @brief Consume a pending signal or wait as a member of this event's FIFO list.
 * @param deadline Optional steady-clock limit.
 * @return True when a signal was acquired.
 */
bool WaitableEvent::WaitImpl(std::optional<Deadline> deadline) {
    std::unique_lock lock(mutex_);
    if (TakeSignalLocked()) {
        return true;
    }
    if (deadline && deadline->IsExpired()) {
        return false;
    }

    Detail::WaitableEventWaiter       waiter;
    Detail::WaitableEventRegistration registration{
        this, &waiter, 0, &Detail::WaitableEventWaiter::Deliver};
    EnqueueLocked(registration);
    lock.unlock();
    const ScopeExit remove([&]() noexcept {
        const std::lock_guard finish(mutex_);
        RemoveLocked(registration);
    });
    return waiter.Wait(deadline).has_value();
}

/**
 * @brief Validate the input, acquire an existing signal, or register a common waiter.
 * @param events Nonempty range of non-null events.
 * @param deadline Optional steady-clock limit.
 * @return Original index selected for this wait, or no value on timeout.
 */
std::optional<std::size_t> WaitableEvent::WaitManyImpl(
    std::span<WaitableEvent* const> events,
    std::optional<Deadline>         deadline) {
    CHECK(!events.empty());
    if (events.size() == 1) {
        CHECK(events.front());
        if (events.front()->WaitImpl(deadline)) {
            return 0;
        }
        return std::nullopt;
    }

    using Registration = Detail::WaitableEventRegistration;
    // Small waits can register without allocating. Larger waits use one stable buffer.
    constexpr std::size_t                          kInlineRegistrations = 8;
    std::array<Registration, kInlineRegistrations> inlineStorage;
    std::vector<Registration>                      extendedStorage;
    std::span<Registration>                        registrations = inlineStorage;
    if (events.size() > inlineStorage.size()) {
        extendedStorage.resize(events.size());
        registrations = extendedStorage;
    } else {
        registrations = registrations.first(events.size());
    }

    std::optional<Detail::WaitableEventWaiter> waiter;
    for (std::size_t index = 0; index < events.size(); ++index) {
        CHECK(events[index]);
        registrations[index] = {events[index], nullptr, index};
    }
    // A total address order prevents lock cycles. For a repeated event retain its first index.
    std::sort(registrations.begin(), registrations.end(), [](const auto& left, const auto& right) {
        if (left.event_ == right.event_) {
            return left.index_ < right.index_;
        }
        return std::less<WaitableEvent*>{}(left.event_, right.event_);
    });
    const auto uniqueEnd = std::unique(
        registrations.begin(), registrations.end(), [](const auto& left, const auto& right) {
            return left.event_ == right.event_;
        });
    registrations =
        registrations.first(static_cast<std::size_t>(uniqueEnd - registrations.begin()));

    {
        std::size_t     locked = 0;
        const ScopeExit unlock([&]() noexcept {
            while (locked != 0) {
                registrations[--locked].event_->mutex_.unlock();
            }
        });
        Registration*   winner = nullptr;
        for (auto& registration : registrations) {
            registration.event_->mutex_.lock();
            ++locked;
            if (registration.event_->signaled_ &&
                (!winner || registration.index_ < winner->index_)) {
                winner = &registration;
            }
        }
        if (winner) {
            static_cast<void>(winner->event_->TakeSignalLocked());
            return winner->index_;
        }
        if (deadline && deadline->IsExpired()) {
            return std::nullopt;
        }
        auto& pending = waiter.emplace();
        for (auto& registration : registrations) {
            registration.context_ = &pending;
            registration.deliver_ = &Detail::WaitableEventWaiter::Deliver;
            registration.event_->EnqueueLocked(registration);
        }
    }

    const ScopeExit remove([&]() noexcept {
        // The waiter lock is released before taking any event lock, including the winner's.
        for (auto& registration : registrations) {
            const std::lock_guard finish(registration.event_->mutex_);
            registration.event_->RemoveLocked(registration);
        }
    });
    return waiter->Wait(deadline);
}

}  // namespace XOS::Common
