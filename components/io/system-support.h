/**
 * @file system-support.h
 * @brief Declares the stream I/O support query.
 */

#ifndef XOS_IO_SYSTEM_SUPPORT_H
#define XOS_IO_SYSTEM_SUPPORT_H

#include "common/types/system-support.h"

namespace XOS::IO {

/**
 * @brief Query the stream I/O capabilities of the current system and build.
 * @details The query does not open devices or request permissions.
 * @return The component's system support level.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::IO

#endif  // XOS_IO_SYSTEM_SUPPORT_H
