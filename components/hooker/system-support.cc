/**
 * @file system-support.cc
 * @brief Reports global input capture support from the compiled backend.
 */

#include "system-support.h"

namespace XOS::Hooker {

/**
 * @brief Classify the input observation backend selected by the build.
 * @details X11 covers a subset of desktop sessions on the supported Unix targets.
 * @return Full support for Win32 and Quartz, partial for X11, or unsupported for a stub.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
#if defined(NXR_HOOKER_X11)
    return SystemSupport::PARTIALLY_SUPPORTED;
#elif defined(NXR_HOOKER_NATIVE)
    return SystemSupport::SUPPORTED;
#else
    return SystemSupport::UNSUPPORTED;
#endif
}

}  // namespace XOS::Hooker
