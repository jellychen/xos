/**
 * @file system-support.cc
 * @brief Reports the availability of native link diagnostics.
 */

#include "system-support.h"

namespace XOS::LinkProbe {

/**
 * @brief Classify link diagnostics according to the compiled socket backend.
 * @return Full support with a native backend or unsupported with the fallback.
 */
SystemSupport IsCurrentSystemSupported() noexcept {
#if defined(XOS_LINK_PROBE_NATIVE)
    return SystemSupport::SUPPORTED;
#else
    return SystemSupport::UNSUPPORTED;
#endif
}

}  // namespace XOS::LinkProbe
