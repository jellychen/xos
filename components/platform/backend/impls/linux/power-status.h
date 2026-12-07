/**
 * @file power-status.h
 * @brief Declares the Linux power-supply snapshot reader.
 */

#ifndef NXR_PLATFORM_BACKEND_IMPLS_LINUX_POWER_STATUS_H
#define NXR_PLATFORM_BACKEND_IMPLS_LINUX_POWER_STATUS_H

#include "../../result.h"
#include "../../status/power-status.h"

#include <filesystem>

namespace XOS::Platform::Internal {

/**
 * @brief Reads the host battery and external supplies from a power-supply class directory.
 * @param supplies Linux sysfs power-supply class directory or an equivalent test fixture.
 * @return The power snapshot or an error traversing the provider directory.
 */
Result<PowerStatus> ReadLinuxPowerStatus(const std::filesystem::path& supplies);

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_IMPLS_LINUX_POWER_STATUS_H
