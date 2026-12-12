/**
 * @file system-support.cc
 * @brief Reports the stream I/O capabilities available on the current system.
 */

#include "system-support.h"
#include "native-platform.h"

namespace XOS::IO {

/**
 * @brief Report the current system and build's stream I/O support.
 * @details The query reflects the compiled file backend. Memory streams are always available.
 * @return The component's system support level.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
#if defined(NXR_IO_GENERIC)
    return SystemSupport::UNSUPPORTED;
#elif defined(NXR_IO_WASM_FILES)
    return SystemSupport::PARTIALLY_SUPPORTED;
#else
    return SystemSupport::SUPPORTED;
#endif
}

}  // namespace XOS::IO
