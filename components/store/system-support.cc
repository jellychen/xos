/**
 * @file system-support.cc
 * @brief Reports the local key-value storage capabilities available on the current system.
 */

#include "system-support.h"

namespace XOS::Store {

/**
 * @brief Report the current system and build's local key-value storage support.
 * @details The linked LevelDB implementation provides the native storage backend.
 * @return The component's system support level.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
#if defined(__wasm__) || defined(__wasi__) || defined(__EMSCRIPTEN__)
    return SystemSupport::UNSUPPORTED;
#else
    return SystemSupport::SUPPORTED;
#endif
}

}  // namespace XOS::Store
