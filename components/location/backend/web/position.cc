/**
 * @file position.cc
 * @brief Bridges browser geolocation and cancels its watcher after one result.
 */

#include "position.h"

#include <cmath>
#include <memory>

#include <emscripten.h>

namespace XOS::Location::Detail {
namespace {

/**
 * @brief Retains the callback and freshness threshold until JavaScript retires the watcher.
 */
struct BrowserRequest {
    /**
     * @brief Completion and cancellation state retained across browser callbacks.
     */
    PositionCallback callback_;
    Cancellation     stop_;

    /**
     * @brief Earliest acceptable fix timestamp.
     */
    std::chrono::system_clock::time_point earliest_;

    /**
     * @brief Total request deadline and accepted position staged before browser cleanup.
     */
    Deadline                deadline_;
    std::optional<Position> fix_;
};

// clang-format off
/**
 * @brief Watch browser fixes until one is accepted or the request ends.
 * @param request Opaque pointer owned by the C++ completion bridge.
 * @param timeout Remaining wait in milliseconds, as measured on the browser thread.
 * @param maximumAge Age limit for cached fixes in milliseconds.
 * @param highAccuracy Nonzero to use the browser's high accuracy mode.
 */
EM_JS(void, StartBrowserWatch, (BrowserRequest* request, int timeout, int maximumAge,
                                 int highAccuracy), {
    let geo;
    let watcher;
    let deadline;
    let poll;
    let finished = false;
    const finish = (status) => {
        if (finished) {
            return;
        }
        finished = true;
        clearTimeout(deadline);
        clearInterval(poll);
        try {
            if (watcher !== undefined) {
                geo.clearWatch(watcher);
            }
        } finally {
            _XosLocationBrowserFinish(request, status);
        }
    };

    try {
        geo = globalThis.navigator?.geolocation;
        if (typeof geo?.watchPosition !== 'function' || typeof geo?.clearWatch !== 'function') {
            finish(globalThis.isSecureContext === false ? 1 : 4);
            return;
        }
        deadline = setTimeout(() => finish(3), timeout);
        poll = setInterval(() => {
            if (!finished && _XosLocationBrowserIsCancelled(request)) {
                finish(5);
            }
        }, 25);
        watcher = geo.watchPosition(({ coords: c, timestamp }) => {
            if (finished) {
                return;
            }
            const code = _XosLocationBrowserReceive(request, c.latitude, c.longitude, timestamp,
                c.accuracy, c.altitude ?? NaN, c.altitudeAccuracy ?? NaN, c.speed ?? NaN,
                c.heading ?? NaN);
            if (code >= 0) {
                finish(code);
            }
        }, (error) => finish(error.code), {
            timeout, maximumAge, enableHighAccuracy: Boolean(highAccuracy)
        });
        if (finished) {
            geo.clearWatch(watcher);
        }
    } catch {
        finish(4);
    }
});
// clang-format on

}  // namespace

/**
 * @brief Check a browser request's shared cancellation handle.
 * @param request Borrowed state that remains live until Finish.
 * @return Nonzero when the request has been cancelled.
 */
extern "C" EMSCRIPTEN_KEEPALIVE int XosLocationBrowserIsCancelled(const BrowserRequest* request) {
    return request->stop_.IsCancelled();
}

/**
 * @brief Report a browser fix if it meets the request settings.
 * @param request Borrowed request awaiting delivery.
 * @param latitude Latitude in decimal degrees.
 * @param longitude Longitude in decimal degrees.
 * @param timestamp Unix epoch milliseconds.
 * @param accuracy Horizontal uncertainty in meters.
 * @param altitude Altitude in meters or NaN.
 * @param verticalAccuracy Vertical uncertainty in meters or NaN.
 * @param speed Speed in meters per second or NaN.
 * @param course Course in degrees from true north or NaN.
 * @return Zero when a position was staged, -1 to continue watching, or a terminal status for
 * Finish.
 */
extern "C" EMSCRIPTEN_KEEPALIVE int XosLocationBrowserReceive(
    BrowserRequest* request,
    double          latitude,
    double          longitude,
    double          timestamp,
    double          accuracy,
    double          altitude,
    double          verticalAccuracy,
    double          speed,
    double          course) {
    if (request->stop_.IsCancelled()) {
        return 5;
    }
    if (Remaining(request->deadline_).count() == 0) {
        return 3;
    }
    if (!std::isfinite(timestamp) || timestamp < 0 || timestamp >= 9.0e12) {
        return 2;
    }

    Position position;
    position.latitude_  = latitude;
    position.longitude_ = longitude;
    position.timestamp_ = std::chrono::system_clock::time_point(
        std::chrono::duration_cast<std::chrono::system_clock::duration>(
            std::chrono::duration<double, std::milli>(timestamp)));
    if (!IsUsable(position, request->earliest_)) {
        return -1;
    }
    if (std::isfinite(accuracy) && accuracy >= 0) {
        position.horizontal_accuracy_meters_ = accuracy;
    }
    if (std::isfinite(altitude)) {
        position.altitude_meters_ = altitude;
    }
    if (std::isfinite(verticalAccuracy) && verticalAccuracy >= 0) {
        position.vertical_accuracy_meters_ = verticalAccuracy;
    }
    if (std::isfinite(speed) && speed >= 0) {
        position.speed_meters_per_second_ = speed;
    }
    if (std::isfinite(course) && course >= 0 && course < 360) {
        position.course_degrees_ = course;
    }
    request->fix_.emplace(position);
    return 0;
}

/**
 * @brief Release the request and report browser failures exactly once.
 * @param request Request whose ownership is transferred back from JavaScript.
 * @param status Geolocation error code or internal completion code.
 */
extern "C" EMSCRIPTEN_KEEPALIVE void XosLocationBrowserFinish(BrowserRequest* request, int status) {
    const std::unique_ptr<BrowserRequest> owned(request);
    Error                                 error = Error::PROVIDER_UNAVAILABLE;
    if (owned->stop_.IsCancelled()) {
        error = Error::CANCELLED;
    } else if (Remaining(owned->deadline_).count() == 0) {
        error = Error::TIMED_OUT;
    } else if (status == 0 && owned->fix_) {
        owned->callback_(PositionResult::Success(*owned->fix_));
        return;
    } else {
        switch (status) {
        case 1:  error = Error::PERMISSION_DENIED; break;
        case 3:  error = Error::TIMED_OUT; break;
        case 4:  error = Error::UNSUPPORTED; break;
        default: break;
        }
    }
    owned->callback_(PositionResult::Failure(error));
}

/**
 * @brief Start watching after a worker has handed ownership to the main browser thread.
 * @param request Owned request released after geolocation completion.
 * @param maximumAge Maximum permitted cached age in milliseconds.
 * @param highAccuracy Whether accurate positioning is preferred.
 */
extern "C" EMSCRIPTEN_KEEPALIVE void
XosLocationStartBrowserWatch(BrowserRequest* request, int maximumAge, int highAccuracy) {
    const auto wait = Remaining(request->deadline_);
    if (request->stop_.IsCancelled() || wait.count() == 0) {
        XosLocationBrowserFinish(request, request->stop_.IsCancelled() ? 5 : 3);
        return;
    }
    StartBrowserWatch(request, static_cast<int>(wait.count()), maximumAge, highAccuracy);
}

/**
 * @brief Start the browser's asynchronous watcher.
 * @param callback Completion retained until the watcher is retired.
 * @param options Accuracy and cache options.
 * @param deadline End of the total request budget.
 * @param stop Shared cancellation handle.
 */
void GetBrowserPosition(
    const PositionCallback& callback,
    const RequestOptions&   options,
    Deadline                deadline,
    const Cancellation&     stop) {
    auto request = std::make_unique<BrowserRequest>(
        BrowserRequest{callback, stop, EarliestFix(options, deadline), deadline, {}});
    const auto maximumAge   = static_cast<int>(options.maximum_age_.count());
    const auto highAccuracy = static_cast<int>(options.high_accuracy_);
#if defined(__EMSCRIPTEN_PTHREADS__)
    // WorkerNavigator has no Geolocation API. Transfer ownership to the browser window.
    MAIN_THREAD_ASYNC_EM_ASM(
        { _XosLocationStartBrowserWatch($0, $1, $2); },
        request.release(),
        maximumAge,
        highAccuracy);
#else
    XosLocationStartBrowserWatch(request.release(), maximumAge, highAccuracy);
#endif
}

/**
 * @brief Indicate that browser-native acquisition must yield to the event loop.
 * @param options Unused accuracy and cache options.
 * @param deadline Unused waiting budget.
 * @param stop Unused cancellation handle.
 * @return WOULD_BLOCK if asynchronous reads are possible, otherwise UNSUPPORTED.
 */
PositionResult
GetSystemPosition(const RequestOptions& options, Deadline deadline, const Cancellation& stop) {
    static_cast<void>(options);
    static_cast<void>(deadline);
    static_cast<void>(stop);
    return PositionResult::Failure(
        IsCurrentSystemSupported() == SystemSupport::UNSUPPORTED ? Error::UNSUPPORTED
                                                                 : Error::WOULD_BLOCK);
}

/**
 * @brief Read whether the browser context is eligible to use geolocation.
 * @param status Output snapshot. JavaScript cannot inspect the device's location switch.
 */
void QuerySystemStatus(LocationStatus& status) {
    /*
     * WorkerNavigator lacks the window's geolocation API. Check the window once, keeping
     * blocked contexts distinct from hosts without a positioning implementation.
     */
    // clang-format off
    const int capability = MAIN_THREAD_EM_ASM_INT({
        try {
            const policy = globalThis.document?.permissionsPolicy ?? globalThis.document?.featurePolicy;
            if (globalThis.isSecureContext === false ||
                (policy?.allowsFeature && !policy.allowsFeature('geolocation'))) {
                return -1;
            }
            const geo = globalThis.navigator?.geolocation;
            return typeof geo?.watchPosition === 'function' &&
                   typeof geo?.clearWatch === 'function' ? 1 : 0;
        } catch {
            return 0;
        }
    });
    // clang-format on
    if (capability == 0) {
        status.support_ = SystemSupport::UNSUPPORTED;
    } else if (capability < 0) {
        status.permission_ = LocationPermissionStatus::DENIED;
    }
}

/**
 * @brief Deliver the browser's reported permission without starting a location watch.
 * @param callback Owned callback pointer transferred back from JavaScript.
 * @param permission Browser permission state, or zero when unknown.
 */
extern "C" EMSCRIPTEN_KEEPALIVE void XosLocationBrowserStatus(
    LocationStatusCallback* callback,
    int                     permission) {
    const std::unique_ptr<LocationStatusCallback> owned(callback);
    auto                                          status = GetLocationStatus();
    if (status.support_ != SystemSupport::UNSUPPORTED &&
        status.permission_ != LocationPermissionStatus::DENIED) {
        switch (permission) {
        case 1:  status.permission_ = LocationPermissionStatus::GRANTED; break;
        case 2:  status.permission_ = LocationPermissionStatus::DENIED; break;
        case 3:  status.permission_ = LocationPermissionStatus::NOT_REQUESTED; break;
        default: break;
        }
    }
    (*owned)(LocationStatusResult::Success(status));
}

/**
 * @brief Start a read-only asynchronous Permissions API query.
 * @param callback Completion retained until resolution.
 */
void QueryBrowserStatus(const LocationStatusCallback& callback) {
    auto owned = std::make_unique<LocationStatusCallback>(callback);
    // clang-format off
    MAIN_THREAD_ASYNC_EM_ASM({
        let finished = false;
        const finish = (permission) => {
            if (finished) {
                return;
            }
            finished = true;
            clearTimeout(deadline);
            _XosLocationBrowserStatus($0, permission);
        };
        const deadline = setTimeout(() => finish(0), 300);
        try {
            const geo = globalThis.navigator?.geolocation;
            if (typeof geo?.watchPosition !== 'function' || typeof geo?.clearWatch !== 'function') {
                finish(0);
                return;
            }
        } catch {
            finish(0);
            return;
        }
        Promise.resolve().then(() => globalThis.navigator?.permissions?.query({name: 'geolocation'}))
            .then((result) => {
                const code = {granted: 1, denied: 2, prompt: 3}[result?.state] ?? 0;
                finish(code);
            }, () => finish(0));
    }, owned.release());
    // clang-format on
}

}  // namespace XOS::Location::Detail
