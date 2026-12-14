/**
 * @file backend.cc
 * @brief Native frame and display operations for HarmonyOS.
 */

#include "../backend.h"
#include "../../system-support.h"

#include <dlfcn.h>
#include <unistd.h>

namespace XOS::Animation {

namespace {

/**
 * @brief ArkUI frame notification with monotonic nanoseconds and cumulative frame count.
 */
using FrameNotification = void (*)(std::uint64_t, std::uint32_t, void*);

/**
 * @brief Runtime-resolved ArkUI entry point for optional frame callback support.
 */
using PostFrame = std::int32_t (*)(void*, void*, FrameNotification);

/**
 * @brief Keep the ArkUI library loaded while the system can execute callbacks.
 * @return Frame registration entry point or null on older devices.
 */
PostFrame ResolvePostFrame() noexcept {
    /*
     * Retain the module for the process lifetime to keep the cached address valid.
     */
    static void* const kLibrary = dlopen("libace_ndk.z.so", RTLD_LAZY | RTLD_LOCAL);
    static const auto  kPost =
        kLibrary ? reinterpret_cast<PostFrame>(dlsym(kLibrary, "OH_ArkUI_PostFrameCallback"))
                  : nullptr;
    return kPost;
}

}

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
    return ResolvePostFrame() ? SystemSupport::PARTIALLY_SUPPORTED : SystemSupport::UNSUPPORTED;
}

namespace Detail {

/**
 * @brief Arm one native frame notification on the calling UI thread.
 * @param ticket Unique batch identifier to pass to Deliver asynchronously.
 * @param window Borrowed native window or null for the primary display clock.
 * @return OK when armed or a platform error.
 */
[[nodiscard]] DisplayStatus Schedule(RequestId ticket, void* window) {
    /*
     * ArkUI aborts calls outside the UI thread. The host must supply its scene context.
     */
    const auto post = ResolvePostFrame();
    if (!post) {
        return DisplayStatus::UNSUPPORTED;
    }
    if (!window) {
        return DisplayStatus::UNSUPPORTED;
    }
    if (gettid() != getpid()) {
        return DisplayStatus::FAILED;
    }
    const auto result = post(
        window, reinterpret_cast<void*>(ticket), [](std::uint64_t time, std::uint32_t, void* data) {
            Deliver(reinterpret_cast<RequestId>(data), time / 1000000.0);
        });
    return result == 0 ? DisplayStatus::OK : DisplayStatus::FAILED;
}

}

}
