/**
 * @file location-status.cc
 * @brief Combines build support with the current native runtime status.
 */

#include "location-status.h"

#include "backend/backend.h"
#include "dispatch.h"

#if defined(__EMSCRIPTEN__)
#include "backend/web/position.h"
#endif

namespace XOS::Location {
namespace {

/**
 * @brief Deliver a snapshot without unwinding a platform scheduler.
 * @param callback Completion function.
 * @param result Snapshot or scheduling error.
 */
void DeliverStatus(const LocationStatusCallback& callback, LocationStatusResult result) noexcept {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    try {
#endif
        callback(std::move(result));
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    } catch (...) {
        // The request was already delivered, so the callback owns its own failures.
    }
#endif
}

}  // namespace

/**
 * @brief Inspect the selected system backend without requesting authorization.
 * @return Snapshot with unknown fields if the system cannot disclose them.
 */
LocationStatus GetLocationStatus() noexcept {
    LocationStatus status;
    status.support_ = Detail::GetBackendSupport();
    if (status.support_ == SystemSupport::UNSUPPORTED) {
        return status;
    }
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    try {
#endif
        Detail::QuerySystemStatus(status);
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    } catch (...) {
        // Return the capability information even if a native query failed.
    }
#endif
    return status;
}

/**
 * @brief Schedule delivery of one status snapshot.
 * @param callback Completion function.
 * @return True when a callback was provided.
 */
bool GetLocationStatusWithCallback(LocationStatusCallback callback) {
    if (!callback) {
        return false;
    }

    /*
     * A missing backend needs neither a worker nor a runtime permission query.
     */
    if (Detail::GetBackendSupport() == SystemSupport::UNSUPPORTED) {
        DeliverStatus(callback, LocationStatusResult::Success(LocationStatus{}));
        return true;
    }
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    try {
#endif
#if defined(__EMSCRIPTEN__)
        Detail::QueryBrowserStatus([callback](LocationStatusResult result) {
            DeliverStatus(callback, std::move(result));
        });
        return true;
#else
    if (Detail::Dispatch([callback] {
            DeliverStatus(callback, LocationStatusResult::Success(GetLocationStatus()));
        })) {
        return true;
    }
#endif
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    } catch (...) {
        // Report the scheduling error through the callback below.
    }
#endif
    DeliverStatus(callback, LocationStatusResult::Failure(Error::PLATFORM_ERROR));
    return true;
}

/**
 * @brief Bind asynchronous status delivery to a future.
 * @return Promise-backed future for the current runtime state.
 */
LocationStatusFuture GetLocationStatusAsync() {
    return Detail::MakeFuture<LocationStatus>(
        [](LocationStatusCallback resolve) { GetLocationStatusWithCallback(std::move(resolve)); });
}

}  // namespace XOS::Location
