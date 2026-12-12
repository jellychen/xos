/**
 * @file system-support.h
 * @brief Declares the compression support query.
 */

#ifndef XOS_ZLIB_SYSTEM_SUPPORT_H
#define XOS_ZLIB_SYSTEM_SUPPORT_H

#include "common/types/system-support.h"
#include "types.h"

namespace XOS::Zlib {

/**
 * @brief Query the compression capabilities of the current system and build.
 * @details The query does not open devices or request permissions.
 * @return The component's system support level.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

/**
 * @brief Query whether the library can encode and decode a particular format.
 * @param format Format to check.
 * @return SUPPORTED for an available codec, otherwise UNSUPPORTED.
 */
[[nodiscard]] SystemSupport GetFormatSupport(Format format) noexcept;

}  // namespace XOS::Zlib

#endif  // XOS_ZLIB_SYSTEM_SUPPORT_H
