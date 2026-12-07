/**
 * @file system-support.cc
 * @brief Reports the stream I/O capabilities available on the current system.
 */

#include "system-support.h"

namespace XOS::IO {

/**
 * @brief Report the current system and build's stream I/O support.
 * @details WebAssembly retains memory streams and uses host-provided filesystem access.
 * @return The component's system support level.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
#if defined(__wasm__) || defined(__wasi__) || defined(__EMSCRIPTEN__)
    return SystemSupport::PARTIALLY_SUPPORTED;
#else
    return SystemSupport::SUPPORTED;
#endif
}

}  // namespace XOS::IO
