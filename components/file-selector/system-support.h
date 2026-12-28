/**
 * @file system-support.h
 * @brief Declares the file selector capability query.
 */

#ifndef XOS_FILE_SELECTOR_SYSTEM_SUPPORT_H
#define XOS_FILE_SELECTOR_SYSTEM_SUPPORT_H

#include "../../common/types/system-support.h"

namespace XOS::FileSelector {

/**
 * @brief Inspect the built-in picker without creating UI or connecting to a display.
 * @return Full for modal and callback selection, partial for callback-only selection,
 *         or unsupported when the application must supply a host.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}

#endif
