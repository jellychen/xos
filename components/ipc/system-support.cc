/**
 * @file system-support.cc
 * @brief Reports the local IPC capabilities available on the current system.
 */

#include "system-support.h"

#include "endpoint.h"

namespace XOS::Ipc {

/**
 * @brief Report the current system and build's local IPC support.
 * @details Only an active native socket or named pipe backend provides local IPC.
 * @return The component's system support level.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
    return IsSupported() ? SystemSupport::SUPPORTED : SystemSupport::UNSUPPORTED;
}

}  // namespace XOS::Ipc
