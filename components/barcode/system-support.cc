/**
 * @file system-support.cc
 * @brief Reports the availability of barcode decoding.
 */

#include "system-support.h"

#include "qr-support.h"

namespace XOS::Barcode {

/**
 * @brief Report support for the portable barcode decoder.
 * @return SUPPORTED for both scalar and accelerated decoders, otherwise UNSUPPORTED.
 */
SystemSupport IsCurrentSystemSupported() noexcept {
    return XOS_BARCODE_HAS_QR ? SystemSupport::SUPPORTED : SystemSupport::UNSUPPORTED;
}

}  // namespace XOS::Barcode
