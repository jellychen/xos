/**
 * @file system-support.h
 * @brief Exposes QR generation availability for the linked library.
 */

#ifndef XOS_COMPONENTS_BARCODE_CREATOR_SYSTEM_SUPPORT_H
#define XOS_COMPONENTS_BARCODE_CREATOR_SYSTEM_SUPPORT_H

#include "../../common/types/system-support.h"

namespace XOS::BarcodeCreator {

/**
 * @brief Queries the portable encoder without allocating memory or probing the host.
 * @return SUPPORTED when this build includes the encoder, otherwise UNSUPPORTED.
 * @details Payload, canvas and output buffer validation are independent of system support.
 */
[[nodiscard]] SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::BarcodeCreator

#endif  // XOS_COMPONENTS_BARCODE_CREATOR_SYSTEM_SUPPORT_H
