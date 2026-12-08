/**
 * @file status-subscription.cc
 * @brief Runs status subscriptions and owns their observation registrations.
 */

#include "status-subscription.h"
#include "../callback-context.h"
#include "../status-internal.h"

#include <algorithm>
#include <utility>

#if defined(NXR_PLATFORM_HAS_STATUS_WORKER)
#include <condition_variable>
#include <mutex>
#include <thread>
#include <type_traits>
#endif

namespace XOS::Platform {

using namespace Internal;

#if defined(NXR_PLATFORM_HAS_STATUS_WORKER)
namespace {

using SteadyClock = std::chrono::steady_clock;

/**
 * @brief Finds the next representable deadline without overflowing the native clock duration.
 * @param now Steady-clock reading used as the starting point.
 * @param interval Requested delay in milliseconds.
 * @return The deadline, or the maximum time point if the delay exceeds the clock's range.
 */
SteadyClock::time_point SampleDeadline(
    SteadyClock::time_point   now,
    std::chrono::milliseconds interval) {
    const auto latest = SteadyClock::time_point::max();
    const auto base   = std::max(now, SteadyClock::time_point{});
    const auto room   = std::chrono::duration_cast<std::chrono::milliseconds>(latest - base);
    return interval > room ? latest : now + interval;
}

/**
 * @brief Identifies snapshot failures that can recover while the observer remains registered.
 * @param snapshot Latest status returned by the worker.
 * @return True for a service or system error that warrants a later read.
 */
bool CanRetryRead(const Result<StatusValue>& snapshot) {
    const auto* error = std::get_if<Error>(&snapshot);
    return error &&
           (error->code_ == ErrorCode::UNAVAILABLE || error->code_ == ErrorCode::SYSTEM_ERROR ||
            error->code_ == ErrorCode::RESOURCE_EXHAUSTED);
}

/**
 * @brief Computes wall-clock elapsed time without overflowing the native duration.
 * @param before First wall-clock reading.
 * @param after Second wall-clock reading.
 * @return Positive or negative elapsed time in the wall clock's tick period.
 */
auto WallElapsed(
    std::chrono::system_clock::time_point before,
    std::chrono::system_clock::time_point after) {
    using NativeDuration = std::chrono::system_clock::duration;
    using UnsignedTick   = std::make_unsigned_t<NativeDuration::rep>;
    using WideDuration   = std::chrono::duration<long double, NativeDuration::period>;

    const auto first    = before.time_since_epoch().count();
    const auto second   = after.time_since_epoch().count();
    const bool reversed = second < first;
    // The ordered magnitude fits in an unsigned count, even across the full signed range.
    const auto ticks = static_cast<UnsignedTick>(reversed ? first : second) -
                       static_cast<UnsignedTick>(reversed ? second : first);
    const auto elapsed = WideDuration(ticks);
    return reversed ? -elapsed : elapsed;
}

/**
 * @brief Compares snapshots using monotonic elapsed time to distinguish clock jumps from ordinary
 * ticks.
 * @param before Previous status snapshot from the same worker.
 * @param after New status snapshot to compare with the previous one.
 * @param elapsed Monotonic duration between status reads.
 * @param jumpThreshold Minimum wall-clock drift considered a clock adjustment.
 * @return True when the status value or a clock observation changed.
 */
bool Changed(
    const Result<StatusValue>& before,
    const Result<StatusValue>& after,
    SteadyClock::duration      elapsed,
    std::chrono::milliseconds  jumpThreshold) {
    const auto* beforeValue = std::get_if<StatusValue>(&before);
    const auto* afterValue  = std::get_if<StatusValue>(&after);
    if (beforeValue && afterValue) {
        const auto* beforeMethod = std::get_if<InputMethodStatus>(beforeValue);
        const auto* afterMethod  = std::get_if<InputMethodStatus>(afterValue);
        if (beforeMethod && afterMethod) {
            return beforeMethod->id_ != afterMethod->id_ ||
                   beforeMethod->mode_id_ != afterMethod->mode_id_;
        }
        const auto* first  = std::get_if<ClockStatus>(beforeValue);
        const auto* second = std::get_if<ClockStatus>(afterValue);
        if (first && second) {
            const auto drift = WallElapsed(first->utc_, second->utc_) - elapsed;
            return first->time_zone_ != second->time_zone_ ||
                   first->utc_offset_ != second->utc_offset_ || drift > jumpThreshold ||
                   drift < -jumpThreshold;
        }
    }
    return before != after;
}

}  // namespace

/**
 * @brief Owns callback synchronization and pending updates for a subscription.
 */
struct StatusSubscription::State {
    /**
     * @brief Stores the application callback independently of native registration and sampling.
     * @param callback Application callback to invoke until cancelled.
     */
    explicit State(StatusCallback callback)
        : callback_(std::make_unique<StatusCallback>(std::move(callback))) {
    }

    /**
     * @brief Coalesces a platform notification and wakes the worker.
     * @param registration Generation assigned to the native observer that sent the signal.
     * @param signal Cause of the requested refresh.
     */
    void Signal(std::uint64_t registration, StatusSignal signal) {
        std::lock_guard lock(mutex_);
        if (stopped_ || registration != registration_) {
            return;
        }
        clock_adjusted_ |= signal == StatusSignal::CLOCK_ADJUSTED;
        source_lost_ |= signal == StatusSignal::SOURCE_LOST;
        reconfigure_ |= signal == StatusSignal::RECONFIGURE;
        invalidated_ |= signal == StatusSignal::INVALIDATED;
        if (!std::exchange(pending_, true)) {
            changed_.notify_all();
        }
    }

    /**
     * @brief Stops delivery without waiting for an unrelated native read to complete.
     */
    void Stop() noexcept {
        std::unique_lock lock(mutex_);
        stopped_ = true;
        changed_.notify_all();
        if (worker_ != std::this_thread::get_id() &&
            !(CallbackContext::Active() && (active_ || releasing_ != std::thread::id{}))) {
            ReleaseCallback(lock);
        }
    }

    /**
     * @brief Cancels and waits for native and application ownership to drain.
     * @param timeout Maximum time the caller can wait, including an active callback.
     * @return True once cleanup completes.
     */
    bool StopAndWait(std::chrono::milliseconds timeout) noexcept {
        std::unique_lock lock(mutex_);
        stopped_ = true;
        changed_.notify_all();
        if (finished_ || worker_ == std::this_thread::get_id() || CallbackContext::Active() ||
            timeout <= std::chrono::milliseconds::zero()) {
            return finished_;
        }
        const auto deadline = SampleDeadline(SteadyClock::now(), timeout);
        const auto drained  = [&] { return finished_; };
        if (deadline == SteadyClock::time_point::max()) {
            changed_.wait(lock, drained);
            return true;
        }
        return changed_.wait_until(lock, deadline, drained);
    }

    /**
     * @brief Releases callback state after native cleanup or a worker failure.
     */
    void Finish() noexcept {
        std::unique_lock lock(mutex_);
        active_  = false;
        stopped_ = true;
        changed_.notify_all();
        ReleaseCallback(lock);
        worker_   = {};
        finished_ = true;
        changed_.notify_all();
    }

    /**
     * @brief Releases captures outside the lock and allows their destructors to cancel again.
     * @param lock Held state lock used to coordinate callback execution and destruction.
     */
    void ReleaseCallback(std::unique_lock<std::mutex>& lock) noexcept {
        const auto caller = std::this_thread::get_id();
        if (releasing_ == caller) {
            return;
        }
        changed_.wait(lock, [&] { return !active_ && releasing_ == std::thread::id{}; });
        if (!callback_) {
            return;
        }
        releasing_    = caller;
        auto callback = std::move(callback_);
        lock.unlock();
        {
            const CallbackContext context;
            callback.reset();
        }
        lock.lock();
        releasing_ = {};
        changed_.notify_all();
    }

    /**
     * @brief Registers native listeners, samples the topic and serializes callback delivery.
     * @param topic Status topic to observe.
     * @param options Sampling and clock detection options.
     * @param weak Weak reference used by callbacks that can outlive a native registration.
     */
    void Run(StatusTopic topic, SubscribeOptions options, const std::weak_ptr<State>& weak) {
        {
            std::lock_guard lock(mutex_);
            worker_ = std::this_thread::get_id();
            if (stopped_) {
                return;
            }
        }
        const auto     observe         = NativeStatusAdapter().observe_;
        constexpr auto kReconnectDelay = std::chrono::seconds(5);
        constexpr auto kFirstReadRetry = std::chrono::seconds(1);
        constexpr auto kMaxReadRetry   = std::chrono::seconds(30);
        const auto     startNative     = [&]() -> NativeObservation {
            if (!observe) {
                return {};
            }
            std::uint64_t registration;
            {
                std::lock_guard lock(mutex_);
                if (stopped_) {
                    return {};
                }
                registration = ++registration_;
            }
            try {
                auto monitor = observe(topic, [weak, registration](StatusSignal signal) {
                    if (const auto current = weak.lock()) {
                        current->Signal(registration, signal);
                    }
                });
                if (monitor.lifetime_) {
                    return monitor;
                }
            } catch (...) {
                // The snapshot reader remains usable if native registration fails.
            }
            // A failed registration may have queued callbacks before returning its result.
            std::lock_guard lock(mutex_);
            ++registration_;
            pending_ = clock_adjusted_ = source_lost_ = reconfigure_ = invalidated_ = false;
            return {};
        };
        // Attach before reading so changes during initialization can wake the worker.
        auto monitor        = startNative();
        auto source         = monitor.lifetime_ ? monitor.source_ : ObservationSource::SAMPLED;
        auto sampleAt       = SteadyClock::now();
        auto retryAt        = sampleAt + kReconnectDelay;
        auto readRetryDelay = kFirstReadRetry;
        // Clock drift needs the last sample, even when it did not produce an event.
        std::optional<Result<StatusValue>> undeliveredClock;
        std::optional<Result<StatusValue>> lastDelivered;
        SteadyClock::time_point            previousTime{};
        std::uint64_t                      sequence = 0;
        std::unique_lock                   lock(mutex_);
        while (!stopped_) {
            // Discovery has its own deadline so it can resume even with sampling disabled.
            const auto deadline =
                !monitor.lifetime_ && observe ? std::min(sampleAt, retryAt) : sampleAt;
            const auto ready = [&] { return stopped_ || pending_; };
            if (deadline == SteadyClock::time_point::max()) {
                changed_.wait(lock, ready);
            } else {
                changed_.wait_until(lock, deadline, ready);
            }
            if (stopped_) {
                return;
            }

            const bool clockAdjusted  = std::exchange(clock_adjusted_, false);
            const bool sourceLost     = std::exchange(source_lost_, false);
            const bool reconfigure    = std::exchange(reconfigure_, false);
            const bool invalidated    = std::exchange(invalidated_, false);
            const auto previousSource = source;
            const bool notified       = std::exchange(pending_, false);
            if (sourceLost || reconfigure) {
                // Native dispatch queues can still deliver old notifications after teardown.
                ++registration_;
            }
            lock.unlock();
            if (sourceLost || reconfigure) {
                source = ObservationSource::SAMPLED;
                monitor.lifetime_.reset();
                retryAt = SteadyClock::now() + kReconnectDelay;
            }
            bool reattached = false;
            if (!monitor.lifetime_ && observe && (reconfigure || SteadyClock::now() >= retryAt)) {
                monitor = startNative();
                if (monitor.lifetime_) {
                    source     = monitor.source_;
                    reattached = true;
                }
                retryAt = SteadyClock::now() + kReconnectDelay;
            }
            const bool sourceChanged = source != previousSource;
            const auto observed      = SteadyClock::now();
            lock.lock();
            // Reattaching may have taken long enough for the application to cancel the worker.
            if (stopped_) {
                return;
            }
            if (!notified && !reattached && observed < sampleAt) {
                // An unsuccessful registration must preserve the caller's sampling schedule.
                continue;
            }
            lock.unlock();
            auto        current   = ReadStatusTopic(topic);
            const bool  retryRead = CanRetryRead(current);
            const auto& previous  = undeliveredClock ? undeliveredClock : lastDelivered;
            const bool  changed =
                !previous || sourceChanged || invalidated ||
                (clockAdjusted && topic == StatusTopic::CLOCK) ||
                Changed(*previous, current, observed - previousTime, options.clock_jump_threshold_);
            lock.lock();
            if (stopped_) {
                return;
            }
            if (changed) {
                const auto  reason = !lastDelivered  ? StatusEventReason::INITIAL
                                     : invalidated   ? StatusEventReason::INVALIDATED
                                     : sourceChanged ? StatusEventReason::SOURCE_CHANGED
                                                     : StatusEventReason::CHANGED;
                StatusEvent event{
                    topic,
                    ++sequence,
                    observed,
                    std::move(lastDelivered),
                    std::move(current),
                    source,
                    reason};
                active_ = true;
                lock.unlock();
                try {
                    const CallbackContext context;
                    (*callback_)(event);
                } catch (...) {
                    // A client exception must not discard the native registration.
                }
                lastDelivered = std::move(event.current_);
                undeliveredClock.reset();
                lock.lock();
                active_ = false;
                if (stopped_) {
                    changed_.notify_all();
                }
            } else if (topic == StatusTopic::CLOCK) {
                undeliveredClock = std::move(current);
            }
            previousTime   = observed;
            const auto now = SteadyClock::now();
            sampleAt       = source == ObservationSource::NATIVE ? SteadyClock::time_point::max()
                                                                 : SampleDeadline(now, options.interval_);
            if (retryRead && sampleAt == SteadyClock::time_point::max()) {
                sampleAt       = SampleDeadline(now, readRetryDelay);
                readRetryDelay = std::min(readRetryDelay * 2, kMaxReadRetry);
            } else {
                readRetryDelay = kFirstReadRetry;
            }
        }
    }

    // The mutex protects callback capture ownership, worker identity and pending signal flags.
    std::unique_ptr<StatusCallback> callback_;
    std::mutex                      mutex_;
    std::condition_variable         changed_;
    std::thread::id                 worker_;
    std::thread::id                 releasing_;
    std::uint64_t                   registration_   = 0;
    bool                            stopped_        = false;
    bool                            finished_       = false;
    bool                            active_         = false;
    bool                            pending_        = false;
    bool                            clock_adjusted_ = false;
    bool                            source_lost_    = false;
    bool                            invalidated_    = false;
    bool                            reconfigure_    = false;
};
#endif

/**
 * @brief Shares cancellation state with the running observation worker.
 * @param state State jointly owned by the handle and worker.
 */
StatusSubscription::StatusSubscription(std::shared_ptr<State> state) : state_(std::move(state)) {
}

/**
 * @brief Cancels delivery before releasing the subscription handle.
 */
StatusSubscription::~StatusSubscription() {
    Cancel();
}

/**
 * @brief Transfers the handle while leaving the worker bound to the same state.
 * @param other Handle to transfer.
 */
StatusSubscription::StatusSubscription(StatusSubscription&& other) noexcept = default;

/**
 * @brief Stops the current subscription before taking ownership of another.
 * @param other Handle to transfer.
 * @return The destination subscription.
 */
StatusSubscription& StatusSubscription::operator=(StatusSubscription&& other) noexcept {
    if (this != &other) {
        Cancel();
        state_ = std::move(other.state_);
    }
    return *this;
}

/**
 * @brief Stops delivery and releases the captures when no callback is executing.
 */
void StatusSubscription::Cancel() noexcept {
#if defined(NXR_PLATFORM_HAS_STATUS_WORKER)
    if (const auto state = state_) {
        state->Stop();
    }
#endif
}

/**
 * @brief Requests cancellation and checks whether native and callback ownership have drained.
 * @param timeout Maximum time to wait from an external thread.
 * @return True when cleanup completed or the handle is empty.
 */
bool StatusSubscription::CancelAndWait(
    [[maybe_unused]] std::chrono::milliseconds timeout) noexcept {
#if defined(NXR_PLATFORM_HAS_STATUS_WORKER)
    const auto state = state_;
    return !state || state->StopAndWait(timeout);
#else
    return true;
#endif
}

/**
 * @brief Uses the shared status worker to report pointer position updates.
 * @param callback Receives pointer status events on the subscription worker.
 * @param options Controls sampling on platforms that need it.
 * @return An owning subscription or an error for the current platform.
 */
Result<StatusSubscription> Backend::SubscribePointerPosition(
    StatusCallback   callback,
    SubscribeOptions options) const {
    return Subscribe(StatusTopic::POINTER, std::move(callback), options);
}

/**
 * @brief Subscribes to clipboard metadata using the shared observation worker.
 * @param callback Receives only revision metadata and observation errors.
 * @param options Controls sampling where required.
 * @return Owning subscription or setup error.
 */
Result<StatusSubscription> Backend::SubscribeClipboard(
    StatusCallback   callback,
    SubscribeOptions options) const {
    return Subscribe(StatusTopic::CLIPBOARD, std::move(callback), options);
}

/**
 * @brief Reports a batch of USB attachments and removals from successive inventories.
 * @param callback Receives changes or an error.
 * @param options Controls native fallback sampling.
 * @return Owning subscription or setup error.
 */
Result<StatusSubscription> Backend::SubscribeUsbDevices(
    UsbCallback      callback,
    SubscribeOptions options) const {
    if (!callback) {
        return Error{ErrorCode::INVALID_ARGUMENT, "A USB callback is required"};
    }
    return Subscribe(
        StatusTopic::USB,
        [callback = std::move(callback),
         previous = std::optional<UsbStatus>{}](const StatusEvent& event) mutable {
            if (const auto* error = std::get_if<Error>(&event.current_)) {
                // A failed read is not evidence that any previously observed device left.
                callback(*error);
                return;
            }
            const auto& current = std::get<UsbStatus>(std::get<StatusValue>(event.current_));
            std::vector<UsbEvent> changes;
            if (previous) {
                auto old = previous->devices_.begin();
                auto now = current.devices_.begin();
                while (old != previous->devices_.end() || now != current.devices_.end()) {
                    if (now == current.devices_.end() ||
                        (old != previous->devices_.end() && old->id_ < now->id_)) {
                        changes.push_back({UsbEventKind::DETACHED, *old++});
                    } else if (old == previous->devices_.end() || now->id_ < old->id_) {
                        changes.push_back({UsbEventKind::ATTACHED, *now++});
                    } else {
                        ++old;
                        ++now;
                    }
                }
            }
            previous = current;
            if (!changes.empty()) {
                callback(std::move(changes));
            }
        },
        options);
}

/**
 * @brief Subscribes to headphone and microphone inventories on the shared status worker.
 * @param callback Receives status snapshots and errors.
 * @param options Controls fallback sampling.
 * @return Owning subscription or setup error.
 */
Result<StatusSubscription> Backend::SubscribeAudioDevices(
    StatusCallback   callback,
    SubscribeOptions options) const {
    return Subscribe(StatusTopic::AUDIO_DEVICES, std::move(callback), options);
}

/**
 * @brief Watches the camera inventory through the shared status worker.
 * @param callback Receives camera snapshots and observation errors.
 * @param options Controls fallback sampling.
 * @return Owning subscription or setup error.
 */
Result<StatusSubscription> Backend::SubscribeCameras(
    StatusCallback   callback,
    SubscribeOptions options) const {
    return Subscribe(StatusTopic::CAMERAS, std::move(callback), options);
}

/**
 * @brief Watches input device attachment through the shared status worker.
 * @param callback Receives attachment snapshots and observation errors.
 * @param options Controls fallback sampling.
 * @return Owning subscription or setup error.
 */
Result<StatusSubscription> Backend::SubscribeInputDevices(
    StatusCallback   callback,
    SubscribeOptions options) const {
    return Subscribe(StatusTopic::INPUT_DEVICES, std::move(callback), options);
}

/**
 * @brief Observes the selected keyboard input source through the shared status worker.
 * @param callback Receives selected source snapshots and errors.
 * @param options Controls periodic reads when native notification coverage is incomplete.
 * @return Owning subscription or a setup error.
 */
Result<StatusSubscription> Backend::SubscribeInputMethod(
    StatusCallback   callback,
    SubscribeOptions options) const {
    return Subscribe(StatusTopic::INPUT_METHOD, std::move(callback), options);
}

/**
 * @brief Observes changes to the interface and address inventory.
 * @param callback Receives snapshots and observation errors.
 * @param options Controls periodic reads when native notification coverage is incomplete.
 * @return Owning subscription or a setup error.
 */
Result<StatusSubscription> Backend::SubscribeNetworkInterfaces(
    StatusCallback   callback,
    SubscribeOptions options) const {
    return Subscribe(StatusTopic::NETWORK_INTERFACES, std::move(callback), options);
}

/**
 * @brief Observes Bluetooth adapter snapshots through the shared status worker.
 * @param callback Receives the initial state, changes and observation errors.
 * @param options Controls fallback sampling.
 * @return Owning subscription or a capability error.
 */
Result<StatusSubscription> Backend::SubscribeBluetoothStatus(
    StatusCallback   callback,
    SubscribeOptions options) const {
    return Subscribe(StatusTopic::BLUETOOTH, std::move(callback), options);
}

/**
 * @brief Watches default audio output level, mute and route through the status worker.
 * @param callback Receives audio snapshots and observation errors on the worker.
 * @param options Controls fallback sampling.
 * @return Owning subscription or setup error.
 */
Result<StatusSubscription> Backend::SubscribeAudioStatus(
    StatusCallback   callback,
    SubscribeOptions options) const {
    return Subscribe(StatusTopic::AUDIO, std::move(callback), options);
}

/**
 * @brief Starts one worker for a supported status topic.
 * @param topic Platform state to observe.
 * @param callback Receives the initial snapshot and subsequent changes.
 * @param options Sampling and clock-change detection settings.
 * @return An owning subscription or the reason the worker could not start.
 */
Result<StatusSubscription>
Backend::Subscribe(StatusTopic topic, StatusCallback callback, SubscribeOptions options) const {
    if (!callback || options.interval_ <= std::chrono::milliseconds::zero() ||
        options.clock_jump_threshold_ <= std::chrono::milliseconds::zero()) {
        return Error{
            ErrorCode::INVALID_ARGUMENT, "A callback and positive sampling durations are required"};
    }
#if defined(NXR_PLATFORM_HAS_STATUS_WORKER)
    if (!SupportsStatusTopic(topic)) {
        return Unsupported();
    }
    auto state = std::make_shared<StatusSubscription::State>(std::move(callback));
    try {
        std::thread([state, topic, options] {
            try {
                state->Run(topic, options, std::weak_ptr<StatusSubscription::State>(state));
            } catch (...) {
                // Preserve teardown if an allocation or native registration fails unexpectedly.
            }
            state->Finish();
        }).detach();
    } catch (const std::system_error& error) {
        return Error{ErrorCode::SYSTEM_ERROR, error.what()};
    }
    return StatusSubscription(std::move(state));
#else
    (void)topic;
    return Unsupported();
#endif
}

}  // namespace XOS::Platform
