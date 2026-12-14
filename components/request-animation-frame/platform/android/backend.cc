/**
 * @file backend.cc
 * @brief Native frame and display operations for android.
 */

#include "../backend.h"
#include "../../system-support.h"

#include <chrono>

#include <android/choreographer.h>
#include <android/looper.h>

namespace XOS::Animation {

/**
 * @brief Find the application window on the UI thread.
 * @param window Receives a borrowed handle valid until native destruction on success.
 * @return OK, NOT_FOUND when no window exists, or UNSUPPORTED.
 */
[[nodiscard]] DisplayStatus GetDefaultWindow(void*& window) {
    (void)window;
    return DisplayStatus::UNSUPPORTED;
}

/**
 * @brief Snapshot connected displays on the UI thread.
 * @param displays Receives the owned snapshot on success.
 * @return OK, NOT_FOUND for no outputs, or a platform error.
 */
[[nodiscard]] DisplayStatus EnumerateDisplays(std::vector<Display>& displays) {
    (void)displays;
    return DisplayStatus::UNSUPPORTED;
}

/**
 * @brief Resolve the output containing the window on the UI thread.
 * @param display Receives current output properties on success.
 * @param window Borrowed native window or null to query the primary display.
 * @return OK, NOT_FOUND for missing resources, or a platform error.
 */
[[nodiscard]] DisplayStatus GetWindowDisplay(Display& display, void* window) {
    (void)display;
    (void)window;
    return DisplayStatus::UNSUPPORTED;
}

/**
 * @brief Ask the desktop to center a normal window on an output on the UI thread.
 * @param id Current display identifier from EnumerateDisplays.
 * @param window Borrowed native window to move or null for the active application window.
 * @return OK when submitted, NOT_FOUND for missing resources, or a platform error.
 */
[[nodiscard]] DisplayStatus MoveWindowToDisplay(DisplayId id, void* window) {
    (void)id;
    (void)window;
    return DisplayStatus::UNSUPPORTED;
}

/**
 * @brief Report native frame and display capabilities without scheduling work.
 * @return Full, partial or unavailable support in the current build and system.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept {
#if __ANDROID_API__ >= 24
    return SystemSupport::PARTIALLY_SUPPORTED;
#else
    return SystemSupport::UNSUPPORTED;
#endif
}

namespace Detail {

/**
 * @brief Arm one native frame notification on the calling UI thread.
 * @param ticket Unique batch identifier to pass to Deliver asynchronously.
 * @param window Borrowed native window or null for the primary display clock.
 * @return OK when armed or a platform error.
 */
[[nodiscard]] DisplayStatus Schedule(RequestId ticket, void* window) {
    (void)window;
#if __ANDROID_API__ >= 24
    /*
     * The NDK delivers callbacks on the requesting looper. Use the 64-bit time API.
     */
    if (!ALooper_forThread()) {
        return DisplayStatus::FAILED;
    }
    auto* source = AChoreographer_getInstance();
    if (!source) {
        return DisplayStatus::FAILED;
    }
#if __ANDROID_API__ >= 29
    AChoreographer_postFrameCallback64(
        source,
        [](int64_t time, void* data) {
            Deliver(reinterpret_cast<RequestId>(data), time / 1000000.0);
        },
        reinterpret_cast<void*>(ticket));
#else
    /*
     * Before API 29 the timestamp wraps every few seconds on 32-bit systems.
     * Sample the monotonic clock at delivery instead of exposing a truncated value.
     */
    AChoreographer_postFrameCallback(
        source,
        [](long, void* data) {
            using namespace std::chrono;
            Deliver(
                reinterpret_cast<RequestId>(data),
                duration<double, std::milli>(steady_clock::now().time_since_epoch()).count());
        },
        reinterpret_cast<void*>(ticket));
#endif
    return DisplayStatus::OK;
#else
    (void)ticket;
    return DisplayStatus::UNSUPPORTED;
#endif
}

}

}
