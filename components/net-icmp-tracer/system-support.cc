/**
 * @file system-support.cc
 * @brief Reports the ICMP route tracing capabilities available on the current system.
 */

#include "system-support.h"

namespace XOS::NetIcmpTracer {

/**
 * @brief Report the current system and build's ICMP route tracing support.
 * @details The query reports whether a native probe backend is compiled.
 * @return The component's system support level.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
#if defined(XOS_ICMP_TRACER_NATIVE)
    return SystemSupport::SUPPORTED;
#else
    return SystemSupport::UNSUPPORTED;
#endif
}

}  // namespace XOS::NetIcmpTracer
