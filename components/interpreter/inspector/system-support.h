/**
 * @file system-support.h
 * @brief Declares the JavaScript inspector support query.
 */

#ifndef XOS_INTERPRETER_INSPECTOR_SYSTEM_SUPPORT_H
#define XOS_INTERPRETER_INSPECTOR_SYSTEM_SUPPORT_H

#include "common/types/system-support.h"

namespace XOS::Interpreter::Inspector {

/**
 * @brief Query the JavaScript inspector capabilities of the current system and build.
 * @details The query does not open devices or request permissions.
 * @return The component's system support level.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::Interpreter::Inspector

#endif  // XOS_INTERPRETER_INSPECTOR_SYSTEM_SUPPORT_H
