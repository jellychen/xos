/**
 * @file location.h
 * @brief Exposes synchronous and asynchronous device positioning.
 */

#ifndef XOS_LOCATION_LOCATION_H
#define XOS_LOCATION_LOCATION_H

#include "location-status.h"
#include "position-future.h"
#include "request-options.h"

#include <type_traits>
#include <utility>

namespace XOS::Location {

/**
 * @brief Get one position before the requested deadline.
 * @param options Timeout, accuracy, cache policy, and optional source.
 * @param stop Optional handle shared with the caller for cancellation.
 * @return Position or a typed failure. Missing system APIs return UNSUPPORTED.
 *         Browser positioning requires an asynchronous call and returns WOULD_BLOCK here.
 */
[[nodiscard]] PositionResult GetCurrentPosition(
    const RequestOptions& options = {},
    const Cancellation&   stop    = {});

/**
 * @brief Start a request and return its future immediately on threaded or browser builds.
 * @param options Preferences copied for the request's lifetime.
 * @param stop Cancellation handle copied for the request's lifetime.
 * @return Future that resolves to a position or a typed failure.
 * @throws std::bad_alloc If completion storage cannot be allocated.
 */
[[nodiscard]] PositionFuture GetCurrentPositionAsync(
    const RequestOptions& options = {},
    const Cancellation&   stop    = {});

/**
 * @brief Start a request and deliver one result to a nonempty callback.
 * @details Native delivery can run on a worker thread. Browser system positioning delivers on the
 * browser window thread. A custom browser source runs on the submitting event loop. Immediate
 * errors and threadless host requests can complete inline. The callback owns its result and must
 * handle any application exceptions itself.
 * @param callback Completion callback copied or moved into the request.
 * @param options Preferences copied for the request's lifetime.
 * @param stop Cancellation handle copied for the request's lifetime.
 * @return False if the callback was empty, otherwise true.
 */
bool GetCurrentPositionWithCallback(
    PositionCallback      callback,
    const RequestOptions& options = {},
    const Cancellation&   stop    = {});

/**
 * @brief Get one position asynchronously and pass the result to a callback.
 * @tparam Callback Callable accepting a position result.
 * @param callback Completion invoked once with a position or a typed failure.
 * @param options Optional timeout, accuracy, cache policy, and source.
 * @param stop Optional shared cancellation handle.
 * @return True when a nonempty callback was submitted.
 * @throws Any exception from constructing the owned callback.
 * @see GetCurrentPositionWithCallback for the callback's execution context.
 */
template <class Callback>
    requires std::is_constructible_v<PositionCallback, Callback>
bool GetCurrentPositionAsync(
    Callback&&            callback,
    const RequestOptions& options = {},
    const Cancellation&   stop    = {}) {
    return GetCurrentPositionWithCallback(std::forward<Callback>(callback), options, stop);
}

}  // namespace XOS::Location

#endif  // XOS_LOCATION_LOCATION_H
