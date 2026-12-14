/**
 * @file request-animation-frame.h
 * @brief Three operations for one-shot animation requests.
 */

#ifndef XOS_RAF_REQUEST_ANIMATION_FRAME_H
#define XOS_RAF_REQUEST_ANIMATION_FRAME_H

#include "system-support.h"

#include <functional>
#include <memory>

namespace XOS::Animation {

/**
 * @brief Lifecycle of a single request on its UI thread.
 */
enum class FrameState {
    /**
     * @brief Empty handle or missing callable.
     */
    INVALID,

    /**
     * @brief Waiting for the next native frame.
     */
    PENDING,

    /**
     * @brief Currently executing.
     */
    RUNNING,

    /**
     * @brief Already delivered.
     */
    COMPLETED,

    /**
     * @brief Cancelled before execution.
     */
    CANCELLED,

    /**
     * @brief No native frame source on this platform.
     */
    UNSUPPORTED,

    /**
     * @brief Native scheduling failed.
     */
    FAILED,
};

/**
 * @brief A one-shot function of monotonic frame time in milliseconds.
 */
using Callback = std::function<void(double)>;

/**
 * @brief Opaque UI-thread token. Copies share state. Dropping a token does not cancel its callback.
 */
class FrameHandle {
private:

    /**
     * @brief Shared lifetime ends when the queue and all client copies release the token.
     */
    std::shared_ptr<FrameState> state_;

    /**
     * @brief Queue one UI callback. Re-register inside it to animate continuously.
     * @param callback Copied callable receiving monotonic milliseconds. Do not throw.
     * @param window Borrowed native window until delivery or cancellation. Null selects the primary
     * display.
     * @return A copyable handle tracking this request, including scheduling failures.
     */
    friend FrameHandle RequestAnimationFrame(const Callback& callback, void* window);

    /**
     * @brief Cancel a pending callback on its UI thread. Safe to repeat or call during dispatch.
     * @param handle Any copy of the original handle. Other states are unchanged.
     */
    friend void CancelAnimationFrame(const FrameHandle& handle) noexcept;

    /**
     * @brief Inspect a request on its UI thread, even after delivery.
     * @param handle Original handle or a copy.
     * @return Current state or INVALID for an empty handle.
     */
    friend FrameState GetAnimationFrameStatus(const FrameHandle& handle) noexcept;
};

/**
 * @brief Request one frame on the UI thread. Register again in the callback to continue.
 * @param callback Copied callable receiving monotonic frame time in milliseconds. Do not throw.
 * @param window Borrowed native application window whose output supplies the refresh clock.
 * Pass the handle itself, never its address, a display ID, a view or a FrameHandle.
 * Null selects the primary display even when the focused window is on another monitor.
 * @return A copyable cancellation token. Inspect GetAnimationFrameStatus for failures.
 * @details Call, cancel and inspect on the same UI thread. Keep its event loop running.
 * Keep the native window and captured references alive until delivery or cancellation.
 * The window selects timing only. The library never draws into it or takes ownership.
 *
 * - macOS uses NSWindow* and iOS/tvOS use UIWindow*, passed as (__bridge void*)window.
 * - Windows uses HWND directly. An internal message-only window delivers notifications
 *   on the requesting thread, independently of the selected monitor.
 * - GTK 3 uses a mapped top-level GtkWindow* on X11 or Wayland. Never pass an XID,
 *   wl_surface* or GdkWindow*. Null requires a mapped surface on the primary monitor.
 *   When no primary is advertised, GTK output zero is the default.
 * - Android, Web and visionOS use the system frame source. Pass null.
 * - HarmonyOS requires the current ArkUI_ContextHandle on its main UI thread.
 *   A missing context cannot be inferred and produces UNSUPPORTED.
 *
 * @code
 * auto frame = RequestAnimationFrame([](double timeMs) { Draw(timeMs); });
 * CancelAnimationFrame(frame);
 * @endcode
 */
[[nodiscard]] FrameHandle RequestAnimationFrame(const Callback& callback, void* window = nullptr);

/**
 * @brief Cancel a pending callback on its UI thread. Safe to repeat or call during dispatch.
 * @param handle Any copy of the original handle. Other states are unchanged.
 */
void CancelAnimationFrame(const FrameHandle& handle) noexcept;

/**
 * @brief Inspect a request on its UI thread, even after delivery.
 * @param handle Original handle or a copy.
 * @return Current state or INVALID for an empty handle.
 */
[[nodiscard]] FrameState GetAnimationFrameStatus(const FrameHandle& handle) noexcept;

}

#endif
