/**
 * @file process-inventory.h
 * @brief Shares the macOS process inventory with the socket owner provider.
 */

#ifndef NXR_OS_BACKEND_MACOS_PROCESS_INVENTORY_H
#define NXR_OS_BACKEND_MACOS_PROCESS_INVENTORY_H

#include "../../result.h"

#include <sys/types.h>
#include <vector>

namespace XOS::OS::Detail {

/**
 * @brief Query libproc for the visible positive PIDs.
 * @return A snapshot or a native error.
 */
Result<std::vector<pid_t>> ListMacPids();

}  // namespace XOS::OS::Detail

#endif  // NXR_OS_BACKEND_MACOS_PROCESS_INVENTORY_H
