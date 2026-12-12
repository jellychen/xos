/**
 * @file unsupported.cc
 * @brief Provides portable results on targets without a USB host backend.
 */

#include "discovery.h"

namespace XOS::Usb::Detail {

/**
 * @brief Report that this build lacks an OS backend.
 * @return False.
 */
bool HasNativeBackend() noexcept {
    return false;
}

/**
 * @brief Report that USB discovery is unavailable.
 * @param output Unused result storage.
 * @param filter Unused device filter.
 * @param complete Unused result status.
 * @return An unsupported operation.
 */
Result<void> Scan(
    [[maybe_unused]] DiscoveryOutput     output,
    [[maybe_unused]] const DeviceFilter* filter,
    [[maybe_unused]] bool*               complete) {
    return Result<void>::Failure({ErrorCode::UNSUPPORTED, "List USB devices"});
}

/**
 * @brief Report that USB descriptor adoption is unavailable.
 * @param value Unused OS descriptor.
 * @return An unsupported operation.
 */
Result<std::unique_ptr<Connection>> Wrap([[maybe_unused]] std::intptr_t value) {
    return Result<std::unique_ptr<Connection>>::Failure(
        {ErrorCode::UNSUPPORTED, "Open USB system handle"});
}

}  // namespace XOS::Usb::Detail
