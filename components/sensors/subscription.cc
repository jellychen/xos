/**
 * @file subscription.cc
 * @brief Schedules sensor reads on a worker thread or the browser event loop.
 */

#include "subscription.h"
#include "validation.h"

#include <atomic>
#include <new>
#include <utility>

#if defined(__EMSCRIPTEN__)
#include <emscripten.h>
#elif !defined(XOS_SENSORS_NO_SCHEDULER)
#include <thread>
#endif

#if defined(XOS_SENSORS_UIKIT)
#include <dispatch/dispatch.h>
#endif

namespace XOS::Sensors {
namespace Detail {

using Clock = std::chrono::steady_clock;

/**
 * @brief Owns asynchronous session state. Only the delivery context touches the Sensor.
 */
struct SubscriptionState {
    /**
     * @brief Prepares the callbacks and the initial session state.
     * @param kind Built-in endpoint type.
     * @param backend Borrowed sensor provider.
     * @param options Session configuration.
     * @param timeout Optional limit on waiting for any reading. Empty limits startup only.
     * @param reader Callback receiving each accepted sample.
     * @param error Callback receiving the terminal failure.
     */
    SubscriptionState(
        Kind                                     kind,
        const Backend&                           backend,
        const Options&                           options,
        std::optional<std::chrono::milliseconds> timeout,
        const Sensor::Callback&                  reader,
        const Subscription::ErrorCallback&       error)
        : sensor_(kind, backend),
          options_(options),
          timeout_(timeout),
          on_reading_(reader),
          on_error_(error) {
#if defined(XOS_SENSORS_UIKIT)
        requires_main_thread_ = kind == Kind::PROXIMITY;
#endif
    }

#if defined(XOS_SENSORS_UIKIT)
    /**
     * @brief True for UIKit endpoints that must open and read on the main thread.
     */
    bool requires_main_thread_ = false;
#endif

    /**
     * @brief Session and its immutable configuration.
     */
    Sensor                                   sensor_;
    Options                                  options_;
    std::optional<std::chrono::milliseconds> timeout_;

    /**
     * @brief Callbacks invoked serially on the worker or browser event loop.
     */
    Sensor::Callback            on_reading_;
    Subscription::ErrorCallback on_error_;

    /**
     * @brief Cancellation and completion flags shared with the handle's owner.
     */
    std::atomic_bool stop_    = false;
    std::atomic_bool running_ = true;

    /**
     * @brief Startup and one-shot flags, next deadline, and latest transient failure.
     */
    bool                             started_               = false;
    bool                             close_before_delivery_ = false;
    std::optional<Clock::time_point> deadline_;
    Error                            last_read_error_{ErrorCode::TIMEOUT};

    /**
     * @brief Terminal diagnostic published before running_ becomes false.
     */
    std::optional<Error> terminal_error_;

#if !defined(__EMSCRIPTEN__) && !defined(XOS_SENSORS_NO_SCHEDULER)
    /**
     * @brief Owned worker thread. Used only for joining or detaching from the handle.
     */
    std::thread worker_;
#endif
};

}  // namespace Detail

namespace {

using Detail::Clock;
using Detail::SubscriptionState;

#if !defined(XOS_SENSORS_NO_SCHEDULER)
/**
 * @brief Closes the sensor, delivers a terminal error and publishes completion.
 * @param state Active asynchronous operation.
 * @param error Optional terminal error.
 */
void Finish(SubscriptionState& state, std::optional<Error> error = std::nullopt) noexcept {
    state.sensor_.Stop();
    if (state.stop_.load()) {
        error.reset();
    }
    state.terminal_error_ = error;
    if (error && state.on_error_) {
        try {
            state.on_error_(*error);
        } catch (...) {
            // The failure handler cannot report its own failure recursively.
        }
    }
    state.running_.store(false);
}

/**
 * @brief Starts the stream once and delivers pending readings without blocking for new data.
 * @param state Scheduled operation to advance.
 * @return True when the operation needs another tick.
 */
bool Tick(SubscriptionState& state) noexcept {
    if (state.stop_.load()) {
        Finish(state);
        return false;
    }

    try {
        if (!state.started_) {
            const auto started = state.sensor_.Start(state.options_);
            if (!started) {
                Finish(state, started.GetError());
                return false;
            }
            state.deadline_ = Clock::now() + state.timeout_.value_or(std::chrono::seconds(1));
            state.started_  = true;
        }

        // Bound the work per tick so a full native queue cannot monopolize the browser.
        for (int delivered = 0; delivered < 16 && !state.stop_.load(); ++delivered) {
            auto sample = state.sensor_.Poll();
            // A native read may have been in flight when Stop was requested.
            if (state.stop_.load()) {
                break;
            }
            if (!sample) {
                if (sample.GetError().CanRetryRead()) {
                    state.last_read_error_ = sample.GetError();
                    break;
                }
                Finish(state, sample.GetError());
                return false;
            }
            if (!sample.GetValue()) {
                break;
            }

            if (state.close_before_delivery_) {
                state.sensor_.Stop();
            }

            bool keep = false;
            try {
                keep = state.on_reading_(*sample.GetValue());
            } catch (...) {
                Finish(state, Error{ErrorCode::CALLBACK_FAILED});
                return false;
            }
            if (!keep) {
                Finish(state);
                return false;
            }
            state.last_read_error_ = {ErrorCode::TIMEOUT};
            if (state.timeout_) {
                state.deadline_ = Clock::now() + *state.timeout_;
            } else {
                state.deadline_.reset();
            }
        }

        if (state.stop_.load()) {
            Finish(state);
            return false;
        }
        if (state.deadline_ && Clock::now() >= *state.deadline_) {
            Finish(state, state.last_read_error_);
            return false;
        }
        return true;
    } catch (const std::bad_alloc&) {
        Finish(state, Error{ErrorCode::RESOURCE_EXHAUSTED});
    } catch (...) {
        Finish(state, Error{ErrorCode::DEVICE_ERROR});
    }
    return false;
}

#if defined(__EMSCRIPTEN__)
/**
 * @brief Progresses a browser operation and reschedules it while samples are needed.
 * @param context Heap-held shared pointer, consumed by the final tick.
 */
void BrowserTick(void* context) {
    auto state = std::unique_ptr<std::shared_ptr<SubscriptionState>>(
        static_cast<std::shared_ptr<SubscriptionState>*>(context));
    if (Tick(**state)) {
        emscripten_async_call(BrowserTick, state.release(), 5);
    }
}
#endif

#if defined(XOS_SENSORS_UIKIT)
/**
 * @brief Advances an iPhone proximity stream on the main dispatch queue.
 * @param context Heap-held shared pointer consumed after the final tick.
 */
void UIKitTick(void* context) {
    auto state = std::unique_ptr<std::shared_ptr<SubscriptionState>>(
        static_cast<std::shared_ptr<SubscriptionState>*>(context));
    if (Tick(**state)) {
        dispatch_after_f(
            dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_MSEC),
            dispatch_get_main_queue(),
            state.release(),
            UIKitTick);
    }
}
#endif

/**
 * @brief Schedules the operation in the system's supported execution context.
 * @param state State that must outlive the generated callback or thread.
 * @param owned True when a handle owns the worker thread, false for a self-finishing future.
 * @return Success or an unavailable scheduler or thread creation failure.
 */
Result<void> Schedule(const std::shared_ptr<SubscriptionState>& state, bool owned) {
#if defined(XOS_SENSORS_UIKIT)
    if (state->requires_main_thread_) {
        auto context = std::make_unique<std::shared_ptr<SubscriptionState>>(state);
        dispatch_async_f(dispatch_get_main_queue(), context.release(), UIKitTick);
        return Result<void>::Success();
    }
#endif

#if defined(__EMSCRIPTEN__)
    static_cast<void>(owned);
    auto context = std::make_unique<std::shared_ptr<SubscriptionState>>(state);
    emscripten_async_call(BrowserTick, context.release(), 0);
    return Result<void>::Success();
#else
    try {
        std::thread worker([state] {
            while (Tick(*state)) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
        });
        if (owned) {
            state->worker_ = std::move(worker);
        } else {
            worker.detach();
        }
        return Result<void>::Success();
    } catch (const std::system_error& error) {
        return Result<void>::Failure({ErrorCode::RESOURCE_EXHAUSTED, error.code().value()});
    }
#endif
}

#endif

/**
 * @brief Validates request fields before scheduling device access.
 * @param kind Requested native sensor kind.
 * @param timeout Optional maximum wait between readings.
 * @param options Session configuration to validate before scheduling.
 * @param backend Borrowed provider, which may be supplied by the application.
 * @return Immediate failure or an empty value when work can be scheduled.
 */
std::optional<Error> CheckRequest(
    Kind                                     kind,
    std::optional<std::chrono::milliseconds> timeout,
    const Options&                           options,
    const Backend&                           backend) noexcept {
    if (kind == Kind::CUSTOM || !Detail::IsValidConfiguration(kind, options) ||
        (timeout && !Detail::IsValidTimeout(*timeout))) {
        return Error{ErrorCode::INVALID_ARGUMENT};
    }
    if (&backend == &SystemBackend() && IsCurrentSystemSupported() == SystemSupport::UNSUPPORTED) {
        return Error{ErrorCode::UNSUPPORTED_PLATFORM};
    }
    return std::nullopt;
}

}  // namespace

/**
 * @brief Holds an operation already prepared by Subscribe.
 * @param state Worker or event loop state.
 */
Subscription::Subscription(std::shared_ptr<Detail::SubscriptionState> state) noexcept
    : state_(std::move(state)) {
}

/**
 * @brief Requests shutdown and releases the execution context.
 */
Subscription::~Subscription() {
    Stop();
#if !defined(__EMSCRIPTEN__) && !defined(XOS_SENSORS_NO_SCHEDULER)
    if (state_->worker_.joinable()) {
        if (state_->worker_.get_id() == std::this_thread::get_id()) {
            state_->worker_.detach();
        } else {
            state_->worker_.join();
        }
    }
#endif
}

/**
 * @brief Signals that no further readings are wanted.
 */
void Subscription::Stop() noexcept {
    state_->stop_.store(true);
}

/**
 * @brief Checks whether startup or delivery is still active.
 * @return True until worker-side cleanup completes.
 */
bool Subscription::IsRunning() const noexcept {
    return state_->running_.load();
}

/**
 * @brief Reads the error after the scheduler has published completion.
 * @return The terminal error, or an empty value for other states.
 */
std::optional<Error> Subscription::GetError() const noexcept {
    if (IsRunning()) {
        return std::nullopt;
    }
    return state_->terminal_error_;
}

/**
 * @brief Starts asynchronous sensor delivery with a caller-owned lifetime handle.
 * @param kind Built-in sensor kind.
 * @param onReading Per-reading callback.
 * @param onError Terminal failure callback.
 * @param options Requested sensor settings.
 * @param timeout Optional maximum sample inactivity period.
 * @param backend Provider borrowed for the operation's lifetime.
 * @return Subscription or an immediate validation or launch error.
 */
Result<std::unique_ptr<Subscription>> Subscribe(
    Kind                                     kind,
    const Sensor::Callback&                  onReading,
    const Subscription::ErrorCallback&       onError,
    const Options&                           options,
    std::optional<std::chrono::milliseconds> timeout,
    const Backend&                           backend) {
    using SubscribeResult = Result<std::unique_ptr<Subscription>>;
    if (!onReading) {
        return SubscribeResult::Failure({ErrorCode::INVALID_ARGUMENT});
    }
    if (const auto error = CheckRequest(kind, timeout, options, backend)) {
        return SubscribeResult::Failure(*error);
    }

#if defined(XOS_SENSORS_NO_SCHEDULER)
    static_cast<void>(onError);
    return SubscribeResult::Failure({ErrorCode::UNSUPPORTED_FEATURE});
#else
    try {
        auto state = std::make_shared<SubscriptionState>(
            kind, backend, options, timeout, onReading, onError);
        auto       handle    = std::unique_ptr<Subscription>(new Subscription(state));
        const auto scheduled = Schedule(state, true);
        if (!scheduled) {
            return SubscribeResult::Failure(scheduled.GetError());
        }
        return SubscribeResult::Success(std::move(handle));
    } catch (const std::bad_alloc&) {
        return SubscribeResult::Failure({ErrorCode::RESOURCE_EXHAUSTED});
    } catch (...) {
        return SubscribeResult::Failure({ErrorCode::CALLBACK_FAILED});
    }
#endif
}

/**
 * @brief Resolves an asynchronous one-shot reading using a standard promise.
 * @param kind Built-in sensor to open.
 * @param timeout Maximum sample wait after the stream opens.
 * @param options Settings used to open the stream.
 * @param backend Provider borrowed until the future becomes ready.
 * @return Future resolved with the first reading or a typed error.
 * @throws std::bad_alloc If the returned future cannot be allocated.
 */
ReadingFuture ReadSensorAsync(
    Kind                      kind,
    std::chrono::milliseconds timeout,
    const Options&            options,
    const Backend&            backend) {
    const auto error = CheckRequest(kind, timeout, options, backend);
#if defined(XOS_SENSORS_NO_STD_FUTURE)
    return ReadingFuture(error.value_or(Error{ErrorCode::UNSUPPORTED_FEATURE}));
#else
    auto promise = std::make_shared<std::promise<Result<Reading>>>();
    auto future  = promise->get_future();
    if (error) {
        promise->set_value(Result<Reading>::Failure(*error));
        return future;
    }

#if defined(XOS_SENSORS_NO_SCHEDULER)
    promise->set_value(Result<Reading>::Failure({ErrorCode::UNSUPPORTED_FEATURE}));
#else
    try {
        const auto delivered = [promise](const Reading& reading) {
            promise->set_value(Result<Reading>::Success(reading));
            return false;
        };
        const auto failed = [promise](const Error& error) {
            promise->set_value(Result<Reading>::Failure(error));
        };
        const auto state =
            std::make_shared<SubscriptionState>(kind, backend, options, timeout, delivered, failed);
        state->close_before_delivery_ = true;
        const auto scheduled          = Schedule(state, false);
        if (!scheduled) {
            promise->set_value(Result<Reading>::Failure(scheduled.GetError()));
        }
    } catch (const std::bad_alloc&) {
        promise->set_value(Result<Reading>::Failure({ErrorCode::RESOURCE_EXHAUSTED}));
    }
#endif
    return future;
#endif
}

}  // namespace XOS::Sensors
