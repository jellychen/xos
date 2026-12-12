/**
 * @file system-support.h
 * @brief Declares the packed value support query.
 */

#ifndef XOS_VAL_SYSTEM_SUPPORT_H
#define XOS_VAL_SYSTEM_SUPPORT_H

#include "common/types/system-support.h"

namespace XOS::Val {

/**
 * @brief Query the packed value capabilities of the current system and build.
 * @details Checks the library build and target representation without allocating.
 * @return SUPPORTED for portable value transfer with the V1 codec, otherwise UNSUPPORTED.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::Val

#endif  // XOS_VAL_SYSTEM_SUPPORT_H
