/**
 * @file system-support.cc
 * @brief Reports the cryptography capabilities available on the current system.
 */

#include "system-support.h"

namespace XOS::Crypto {

/**
 * @brief Report the current system and build's cryptography support.
 * @details The component requires an OpenSSL provider build and has no WebAssembly backend.
 * @return The component's system support level.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
#if defined(__wasm__) || defined(__wasi__) || defined(__EMSCRIPTEN__)
    return SystemSupport::UNSUPPORTED;
#else
    return SystemSupport::SUPPORTED;
#endif
}

}  // namespace XOS::Crypto
