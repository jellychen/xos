/**
 * @file process-inspection.h
 * @brief Declares platform providers for process snapshots.
 */

#ifndef NXR_OS_BACKEND_PROCESS_INSPECTION_H
#define NXR_OS_BACKEND_PROCESS_INSPECTION_H

#include "../process.h"

#if defined(NXR_OS_HAS_BSD_PROCESS_BACKEND) && (defined(__FreeBSD__) || defined(__NetBSD__))
#define NXR_OS_HAS_PROCESS_INVENTORY
#endif

namespace XOS::OS::Detail {

/**
 * @brief Enumerate process identities visible to the caller.
 * @return A native process snapshot or an error.
 */
Result<std::vector<ProcessInfo>> ReadProcesses();

/**
 * @brief Read all available details of a single process.
 * @param pid Validated positive native process ID.
 * @param details Whether to collect resource counters in addition to identity.
 * @return The available process fields or a native error.
 */
Result<ProcessInfo> ReadProcessInfo(std::int64_t pid, bool details);

}  // namespace XOS::OS::Detail

#endif  // NXR_OS_BACKEND_PROCESS_INSPECTION_H
