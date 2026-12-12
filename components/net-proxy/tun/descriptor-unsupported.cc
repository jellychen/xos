/**
 * @file descriptor-unsupported.cc
 * @brief Reports that POSIX descriptor adoption is unavailable on this target.
 */

#include "network-backend.h"

#include "virtual-network.h"

namespace XOS::NetProxy {

/**
 * @brief Report that this backend never consumes the caller's descriptor.
 * @return False.
 */
bool VirtualNetwork::SupportsDescriptor() noexcept {
    return false;
}

}  // namespace XOS::NetProxy

namespace XOS::NetProxy::Detail {

/**
 * @brief Reject descriptor adoption on a non-POSIX target.
 * @param descriptor Unused descriptor which remains caller-owned.
 * @param name Unused device name.
 * @return Operation not supported.
 */
Result<std::unique_ptr<PacketDevice>> AdoptVirtualNetworkDescriptor(
    int              descriptor,
    std::string_view name) {
    static_cast<void>(descriptor);
    static_cast<void>(name);
    return Result<std::unique_ptr<PacketDevice>>::Failure(
        std::make_error_code(std::errc::operation_not_supported));
}

}  // namespace XOS::NetProxy::Detail
