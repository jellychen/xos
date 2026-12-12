/**
 * @file system-support.h
 * @brief Declares the component runtime's platform capability query.
 */

#ifndef XOS_XCOM_SYSTEM_SUPPORT_H
#define XOS_XCOM_SYSTEM_SUPPORT_H

#include "../../common/types/system-support.h"

namespace XOS::Xcom {

/**
 * @brief Query available registration modes without creating a registry or loading code.
 * @return SUPPORTED for linked and dynamic plugins, PARTIALLY_SUPPORTED for linked plugins only.
 */
[[nodiscard]] SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::Xcom

#endif  // XOS_XCOM_SYSTEM_SUPPORT_H
