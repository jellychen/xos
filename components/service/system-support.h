/**
 * @file system-support.h
 * @brief Declares the service support query.
 */

#ifndef XOS_SERVICE_SYSTEM_SUPPORT_H
#define XOS_SERVICE_SYSTEM_SUPPORT_H

#if __has_include("common/types/system-support.h")
#include "common/types/system-support.h"
#else
#include "../../common/types/system-support.h"
#endif

namespace XOS::Service {

/**
 * @brief Query which portion of the listener protocols is available.
 * @details The query checks the build and system without creating an event loop or listener.
 * @return Full support for all protocols, partial for a subset, or unsupported when none work.
 */
[[nodiscard]] SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::Service

#endif  // XOS_SERVICE_SYSTEM_SUPPORT_H
