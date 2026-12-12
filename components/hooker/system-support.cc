/**
 * @file system-support.cc
 * @brief Reports global input capture support from the compiled backend.
 */

#include "system-support.h"

#if defined(NXR_HOOKER_X11)
#include <cstdlib>
#include <string_view>
#endif

namespace XOS::Hooker {

/**
 * @brief Classify the input observation backend selected by the build.
 * @details XWayland may advertise DISPLAY even though it cannot observe the entire desktop.
 * @return Full support for Win32 and Quartz, partial for X11, or unsupported otherwise.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
#if defined(NXR_HOOKER_X11)
    /*
     * Prefer the declared session type over an inherited Wayland socket name.
     */
    if (const char* session = std::getenv("XDG_SESSION_TYPE"); session && *session) {
        return std::string_view(session) == "wayland" ? SystemSupport::UNSUPPORTED
                                                      : SystemSupport::PARTIALLY_SUPPORTED;
    }

    /*
     * A compositor socket is a fallback signal when the session manager sets no type.
     */
    const char* wayland = std::getenv("WAYLAND_DISPLAY");
    return wayland && *wayland ? SystemSupport::UNSUPPORTED : SystemSupport::PARTIALLY_SUPPORTED;
#elif defined(NXR_HOOKER_NATIVE)
    return SystemSupport::SUPPORTED;
#else
    return SystemSupport::UNSUPPORTED;
#endif
}

}  // namespace XOS::Hooker
