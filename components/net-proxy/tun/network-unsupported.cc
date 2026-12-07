/**
 * @file network-unsupported.cc
 * @brief Returns an explicit failure on platforms requiring a host-created device.
 */

#include "network-backend.h"

namespace XOS::NetProxy::Detail {

/**
 * @brief Report that this build requires a host to open the device.
 * @return False.
 */
bool SupportsVirtualNetwork() noexcept {
    return false;
}

/**
 * @brief Reject direct creation without a native backend.
 * @param options Requested configuration, unused.
 * @return Operation not supported.
 */
Result<std::unique_ptr<PacketDevice>> OpenVirtualNetwork(const NetworkOptions& options) {
    static_cast<void>(options);
    return Result<std::unique_ptr<PacketDevice>>::Failure(
        std::make_error_code(std::errc::operation_not_supported));
}

}  // namespace XOS::NetProxy::Detail
