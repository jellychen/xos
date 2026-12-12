/**
 * @file system-support.h
 * @brief Declares the read-only archive support query.
 */

#ifndef XOS_ROF_SYSTEM_SUPPORT_H
#define XOS_ROF_SYSTEM_SUPPORT_H

#include "common/types/system-support.h"

namespace XOS::Rof {

/**
 * @brief Query the read-only archive capabilities of the current system and build.
 * @details The query performs no I/O. Partial support permits archive reads but lacks native
 *          directory enumeration for packing and local walks. An unsupported build returns
 *          std::errc::operation_not_supported from all operations that return a Result.
 * @return The component's system support level.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::Rof

#endif  // XOS_ROF_SYSTEM_SUPPORT_H
