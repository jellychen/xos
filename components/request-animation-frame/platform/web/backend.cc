/**
 * @file backend.cc
 * @brief Native frame and display operations for web.
 */

#include "../backend.h"
#include "../../system-support.h"

#include <emscripten.h>
#include <emscripten/html5.h>
#include <emscripten/threading.h>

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
    return EM_ASM_INT({ return typeof globalThis.requestAnimationFrame == "function" ? 1 : 0; })
               ? SystemSupport::PARTIALLY_SUPPORTED
               : SystemSupport::UNSUPPORTED;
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
    if (!emscripten_is_main_browser_thread()) {
        return DisplayStatus::FAILED;
    }
    if (IsCurrentSystemSupported() == SystemSupport::UNSUPPORTED) {
        return DisplayStatus::UNSUPPORTED;
    }
    /*
     * Browsers may wrap their frame counters to zero. Never use that value as a sentinel.
     */
    const auto native = emscripten_request_animation_frame(
        [](double time, void* data) {
            Deliver(reinterpret_cast<RequestId>(data), time);
            return false;
        },
        reinterpret_cast<void*>(ticket));
    SetCancellation(ticket, [native] { emscripten_cancel_animation_frame(native); });
    return DisplayStatus::OK;
}

}

}
