/**
 * @file system-support.h
 * @brief Declares the clipboard component's platform support query.
 */

#ifndef XOS_CLIPBOARD_SYSTEM_SUPPORT_H
#define XOS_CLIPBOARD_SYSTEM_SUPPORT_H

#include "common/types/system-support.h"

namespace XOS::Clipboard {

/**
 * @brief Query the system integration available in the current build.
 * @details The query does not access clipboard contents or prompt for permissions.
 * @return Full clipboard and drag support, clipboard-only support, or unsupported.
 */
[[nodiscard]] SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::Clipboard

#endif  // XOS_CLIPBOARD_SYSTEM_SUPPORT_H
