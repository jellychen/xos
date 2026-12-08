/**
 * @file scan-result.h
 * @brief Portable result for discovery with or without native multicast.
 */

#ifndef XOS_LANHELLO_SCAN_RESULT_H
#define XOS_LANHELLO_SCAN_RESULT_H

#include "device.h"

#include <system_error>
#include <vector>

namespace XOS::LanHello {

/**
 * @brief Contains the devices found by a scan or the error that prevented it.
 */
struct ScanResult {
    /**
     * @brief Discovered devices. A successful scan may have no devices.
     */
    std::vector<Device> devices_;

    /**
     * @brief Zero on success, or a platform error including operation_not_supported.
     */
    std::error_code error_;
};

/**
 * @brief Check whether the build and runtime can provide a native UDP multicast backend.
 * @return True if a native backend and its required runtime interfaces are present. Network
 * availability and permissions are checked separately when publishing or scanning.
 */
[[nodiscard]] bool IsSupported() noexcept;

}  // namespace XOS::LanHello

#endif  // XOS_LANHELLO_SCAN_RESULT_H
