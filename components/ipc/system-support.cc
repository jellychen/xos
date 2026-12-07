/**
 * @file system-support.cc
 * @brief Reports the local IPC capabilities available on the current system.
 */

#include "system-support.h"

namespace XOS::Ipc {

/**
 * @brief Report the current system and build's local IPC support.
 * @details Only an active native socket or named pipe backend provides local IPC.
 * @return The component's system support level.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
#if defined(XOS_IPC_NATIVE)
    return SystemSupport::SUPPORTED;
#else
    return SystemSupport::UNSUPPORTED;
#endif
}

}  // namespace XOS::Ipc
