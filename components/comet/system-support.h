/**
 * @file system-support.h
 * @brief Reports whether the build provides native Comet client and server transports.
 */

#ifndef XOS_COMET_SYSTEM_SUPPORT_H
#define XOS_COMET_SYSTEM_SUPPORT_H

#include <common/types/system-support.h>

namespace XOS::Comet {

/**
 * @brief Query the current target without starting an endpoint.
 * @return SUPPORTED for native TCP and KCP builds, UNSUPPORTED otherwise.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::Comet

#endif
