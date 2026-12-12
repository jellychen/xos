/**
 * @file system-support.cc
 * @brief Reports the capabilities of the linked interpreter backend.
 */

#include "system-support.h"

#include "../interpreter/system-support.h"

namespace XOS::InterpreterBinding {

/**
 * @brief Query the backend shared by all built-in extensions.
 * @return The interpreter's support level for this build.
 */
SystemSupport IsCurrentSystemSupported() noexcept {
    return Interpreter::IsCurrentSystemSupported();
}

}  // namespace XOS::InterpreterBinding
