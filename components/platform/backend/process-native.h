/**
 * @file process-native.h
 * @brief Declares native process inspection and application-lock entry points.
 */

#ifndef NXR_PLATFORM_BACKEND_PROCESS_NATIVE_H
#define NXR_PLATFORM_BACKEND_PROCESS_NATIVE_H

#include "result.h"
#include "system/process-info.h"

#include <memory>
#include <vector>

namespace XOS::Platform::Internal {

/**
 * @brief Reads the current native process inventory.
 * @return Visible processes or a native enumeration error.
 */
Result<std::vector<ProcessInfo>> ReadNativeProcesses();

/**
 * @brief Reads one native process.
 * @param pid Positive process identifier.
 * @return Accessible process details or an error.
 */
Result<ProcessInfo> ReadNativeProcess(std::uint32_t pid);

/**
 * @brief Checks whether the current execution context exposes process enumeration.
 * @return Native capability availability.
 */
Availability NativeProcessAvailability();

/**
 * @brief Acquires an exclusive native lock on a stable application-owned file.
 * @param path Absolute file path within the configured application data directory.
 * @return Owning native token, CONFLICT for an active instance, or an access error.
 */
Result<std::shared_ptr<void>> LockNativeApplication(const std::filesystem::path& path);

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_PROCESS_NATIVE_H
