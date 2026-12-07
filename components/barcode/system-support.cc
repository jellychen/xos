/**
 * @file system-support.cc
 * @brief Reports the availability of barcode decoding.
 */

#include "system-support.h"

namespace XOS::Barcode {

/**
 * @brief Report support for the portable barcode decoder.
 * @return Full support on every build target.
 */
SystemSupport IsCurrentSystemSupported() noexcept {
    return SystemSupport::SUPPORTED;
}

}  // namespace XOS::Barcode
