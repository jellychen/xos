/**
 * @file system-support.cc
 * @brief Reports the capture capabilities available on the current system.
 */

#include "system-support.h"

namespace XOS::Capture {

/**
 * @brief Report the current system and build's capture support.
 * @details Mobile capture and Unix desktops without both display backends expose a subset.
 * @return The component's system support level.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
#if defined(XOS_CAPTURE_DESKTOP) || \
    (defined(NXR_CAPTURE_HAS_X11) && defined(NXR_CAPTURE_HAS_WAYLAND))
    return SystemSupport::SUPPORTED;
#elif defined(XOS_CAPTURE_NATIVE)
    return SystemSupport::PARTIALLY_SUPPORTED;
#else
    return SystemSupport::UNSUPPORTED;
#endif
}

}  // namespace XOS::Capture
