/**
 * @file system-support.cc
 * @brief Reports the networking capabilities available on the current system.
 */

#include "system-support.h"

namespace Net {

/**
 * @brief Report the current system and build's networking support.
 * @details Builds with any disabled protocol expose a subset.
 * @return The component's system support level.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
#if defined(__wasm__) || defined(__wasi__) || defined(__EMSCRIPTEN__)
    return XOS::SystemSupport::UNSUPPORTED;
#elif defined(NXR_NET_COMPLETE_PROTOCOL_SET)
    return XOS::SystemSupport::SUPPORTED;
#else
    return XOS::SystemSupport::PARTIALLY_SUPPORTED;
#endif
}

}  // namespace Net
