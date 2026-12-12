/**
 * @file system-support.cc
 * @brief Reports the JavaScript inspector capabilities available on the current system.
 */

#include "system-support.h"

namespace XOS::Interpreter::Inspector {

/**
 * @brief Report the current system and build's JavaScript inspector support.
 * @details The inspector requires both a compatible backend and the WebSocket transport.
 * @return The component's system support level.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
#if defined(XOS_INTERPRETER_HAS_INSPECTOR) && XOS_INTERPRETER_HAS_INSPECTOR
    return SystemSupport::SUPPORTED;
#else
    return SystemSupport::UNSUPPORTED;
#endif
}

}  // namespace XOS::Interpreter::Inspector
