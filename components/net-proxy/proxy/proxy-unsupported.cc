/**
 * @file proxy-unsupported.cc
 * @brief Reports an unavailable desktop proxy configuration backend.
 */

#include "proxy-backend.h"

namespace XOS::NetProxy::Detail {

/**
 * @brief Report that this build lacks a native desktop proxy backend.
 * @return False.
 */
bool SupportsProxy() noexcept {
    return false;
}

/**
 * @brief Reject changes on the unsupported backend.
 * @param options Validated settings, unused by this backend.
 * @return Operation not supported.
 */
Result<RestoreProxy> ApplyProxy(const ProxyOptions& options) {
    static_cast<void>(options);
    return Result<RestoreProxy>::Failure(std::make_error_code(std::errc::operation_not_supported));
}

}  // namespace XOS::NetProxy::Detail
