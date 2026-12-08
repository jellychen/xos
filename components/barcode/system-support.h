/**
 * @file system-support.h
 * @brief Declares the barcode support query.
 */

#ifndef XOS_BARCODE_SYSTEM_SUPPORT_H
#define XOS_BARCODE_SYSTEM_SUPPORT_H

#include "common/types/system-support.h"

namespace XOS::Barcode {

/**
 * @brief Query the barcode decoding capabilities of the current system and build.
 * @return The component's system support level.
 */
[[nodiscard]] SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::Barcode

#endif  // XOS_BARCODE_SYSTEM_SUPPORT_H
