/**
 * @file system-support.h
 * @brief Declares the native code generation capability query.
 */

#ifndef XOS_ASM_SYSTEM_SUPPORT_H
#define XOS_ASM_SYSTEM_SUPPORT_H

#include "../../common/types/system-support.h"

namespace XOS::ASM {

/**
 * @brief Probes executable memory and the selected integer encoder without calling code.
 * @return SUPPORTED for full function emission, PARTIALLY_SUPPORTED for raw or binary
 * publication only, or UNSUPPORTED when executable memory cannot be published.
 * @details Allocates and immediately releases one mapping. Results are not cached.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}

#endif
