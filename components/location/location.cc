/**
 * @file location.cc
 * @brief Dispatches one-shot reads and gives each entry point consistent failure semantics.
 */

#include "location.h"

#include "backend/backend.h"
#include "dispatch.h"

#if defined(__EMSCRIPTEN__)
#include "backend/web/position.h"
#endif

#include <utility>

namespace XOS::Location {
namespace {

/**
 * @brief Limit time arithmetic and keep platform timeout parameters representable.
 */
constexpr auto kMaximumTimeout = std::chrono::hours(24);

/**
 * @brief Validate options before interacting with a provider.
 * @param options Requested time limits and provider parameters.
 * @return False when an option cannot be represented or passed to the backend.
 */
bool AreOptionsValid(const RequestOptions& options) noexcept {
    return options.timeout_.count() > 0 && options.timeout_ <= kMaximumTimeout &&
           options.maximum_age_.count() >= 0 && options.maximum_age_ <= kMaximumTimeout &&
           options.desktop_id_.find('\0') == std::string::npos;
}

/**
 * @brief Resolve end-of-request conditions in order of precedence.
 * @param deadline End of the total request budget.
 * @param stop Shared cancellation handle.
 * @return Cancellation or timeout, or an empty result while the request is active.
 */
std::optional<Error> RequestFailure(Detail::Deadline deadline, const Cancellation& stop) noexcept {
    if (stop.IsCancelled()) {
        return Error::CANCELLED;
    }
    if (Detail::Remaining(deadline).count() == 0) {
        return Error::TIMED_OUT;
    }
    return std::nullopt;
}

/**
 * @brief Read through the selected provider and normalize its result.
 * @param options Validated request preferences.
 * @param deadline End of the total request budget.
 * @param stop Shared cancellation handle.
 * @return Fix or a typed failure.
 */
PositionResult
ReadPosition(const RequestOptions& options, Detail::Deadline deadline, const Cancellation& stop) {
    if (const auto failure = RequestFailure(deadline, stop)) {
        return PositionResult::Failure(*failure);
    }

    // A provider exception must reach callers through the same result as a platform failure.
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    try {
#endif
        auto result = options.provider_ ? options.provider_(options, deadline, stop)
                                        : Detail::GetSystemPosition(options, deadline, stop);
        if (const auto failure = RequestFailure(deadline, stop)) {
            return PositionResult::Failure(*failure);
        }
        if (result && (!IsValidPosition(result.GetValue()) ||
                       !Detail::IsPlausibleTimestamp(result.GetValue().timestamp_))) {
            return PositionResult::Failure(Error::INVALID_DATA);
        }
        return result;
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    } catch (...) {
        return PositionResult::Failure(
            RequestFailure(deadline, stop).value_or(Error::PLATFORM_ERROR));
    }
#endif
}

/**
 * @brief Invoke a callback without passing exceptions through a worker or OS event loop.
 * @param callback Completion to invoke.
 * @param result Position or failure to deliver.
 */
void Deliver(const PositionCallback& callback, PositionResult result) noexcept {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    try {
#endif
        callback(std::move(result));
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    } catch (...) {
        // There is no second completion for errors in user code.
    }
#endif
}

}  // namespace

/**
 * @brief Read one fix on the current thread.
 * @param options Request preferences.
 * @param stop Shared cancellation handle.
 * @return Fix or a typed failure.
 */
PositionResult GetCurrentPosition(const RequestOptions& options, const Cancellation& stop) {
    if (!AreOptionsValid(options)) {
        return PositionResult::Failure(Error::INVALID_ARGUMENT);
    }
    return ReadPosition(options, std::chrono::steady_clock::now() + options.timeout_, stop);
}

/**
 * @brief Schedule a read and deliver exactly one result.
 * @param callback Completion to invoke.
 * @param options Request preferences copied before asynchronous execution.
 * @param stop Shared cancellation handle copied before asynchronous execution.
 * @return True if a callback was provided.
 */
bool GetCurrentPositionWithCallback(
    PositionCallback      callback,
    const RequestOptions& options,
    const Cancellation&   stop) {
    if (!callback) {
        return false;
    }
    if (!AreOptionsValid(options)) {
        Deliver(callback, PositionResult::Failure(Error::INVALID_ARGUMENT));
        return true;
    }
    if (stop.IsCancelled()) {
        Deliver(callback, PositionResult::Failure(Error::CANCELLED));
        return true;
    }

    /*
     * Report missing system support before scheduling, even with a very short deadline.
     * Explicit providers remain available on every target.
     */
    if (!options.provider_ && Detail::GetBackendSupport() == SystemSupport::UNSUPPORTED) {
        Deliver(callback, PositionResult::Failure(Error::UNSUPPORTED));
        return true;
    }

    // Set the deadline at submission so dispatch time is part of the caller's budget.
    const auto deadline = std::chrono::steady_clock::now() + options.timeout_;
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    try {
#endif
#if defined(__EMSCRIPTEN__)
        if (!options.provider_) {
            Detail::GetBrowserPosition(
                [callback](PositionResult result) { Deliver(callback, std::move(result)); },
                options,
                deadline,
                stop);
            return true;
        }
#endif
        if (!Detail::Dispatch([callback, options, deadline, stop] {
                Deliver(callback, ReadPosition(options, deadline, stop));
            })) {
            Deliver(callback, PositionResult::Failure(Error::PLATFORM_ERROR));
        }
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    } catch (...) {
        Deliver(callback, PositionResult::Failure(Error::PLATFORM_ERROR));
    }
#endif
    return true;
}

/**
 * @brief Start a position read and bind its completion to the returned promise state.
 * @param options Request preferences.
 * @param stop Shared cancellation handle.
 * @return Future for the location result.
 */
PositionFuture GetCurrentPositionAsync(const RequestOptions& options, const Cancellation& stop) {
    return Detail::MakeFuture<Position>([&](PositionCallback resolve) {
        GetCurrentPositionWithCallback(std::move(resolve), options, stop);
    });
}

}  // namespace XOS::Location
