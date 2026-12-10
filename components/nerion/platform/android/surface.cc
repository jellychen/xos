/**
 * @file surface.cc
 * @brief Balances the native window reference across renderer detach and failed initialization.
 */

#include "surface.h"

#include <android/native_window.h>

#include <stdexcept>

namespace XOS::Nerion {

/**
 * @brief Keep an Android window alive while the graphics backend owns its surface.
 * @param window Valid native window from the host creation callback.
 * @return Surface holding one independent native reference.
 */
Surface AndroidWindowSurface(ANativeWindow* window) {
    if (!window) {
        throw std::invalid_argument("Expected an Android native window");
    }

    // The shared pointer also releases the acquired reference if its control block allocation
    // fails.
    ANativeWindow_acquire(window);
    return Surface::Retain(
        SurfaceKind::ANDROID_WINDOW, std::shared_ptr<ANativeWindow>{window, ANativeWindow_release});
}

}  // namespace XOS::Nerion
