/**
 * @file system-support.cc
 * @brief Reports the networking capabilities available on the current system.
 */

#include "system-support.h"

namespace Net {

/**
 * @brief Report the current system and build's networking support.
 * @details The HTTP-only profile and builds without the optional protocols expose a subset.
 * @return The component's system support level.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
#if defined(__wasm__) || defined(__wasi__) || defined(__EMSCRIPTEN__)
    return XOS::SystemSupport::UNSUPPORTED;
#elif defined(NXR_NET_SSH_ENABLED) && defined(NXR_NET_SMB_ENABLED) && \
    defined(NXR_NET_CAPTURE_ENABLED)
    return XOS::SystemSupport::SUPPORTED;
#else
    return XOS::SystemSupport::PARTIALLY_SUPPORTED;
#endif
}

}  // namespace Net
