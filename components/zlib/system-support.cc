/**
 * @file system-support.cc
 * @brief Reports the compression capabilities available on the current system.
 */

#include "system-support.h"

namespace XOS::Zlib {

/**
 * @brief Report the current system and build's compression support.
 * @details The built library includes the zlib, Brotli and Zstandard codecs.
 * @return The component's system support level.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
    return SystemSupport::SUPPORTED;
}

}  // namespace XOS::Zlib
