/**
 * @file system-support.cc
 * @brief Reports the JavaScript interpreter capabilities available on the current system.
 */

#include "system-support.h"

namespace XOS::Interpreter {

/**
 * @brief Report the current system and build's JavaScript interpreter support.
 * @details The V8 backend is built for desktop macOS, Linux and Windows.
 * @return The component's system support level.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
#if defined(XOS_INTERPRETER_DESKTOP)
    return SystemSupport::SUPPORTED;
#else
    return SystemSupport::UNSUPPORTED;
#endif
}

}  // namespace XOS::Interpreter
