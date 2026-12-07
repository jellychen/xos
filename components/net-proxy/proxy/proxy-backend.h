/**
 * @file proxy-backend.h
 * @brief Declares the selected native system proxy implementation.
 */

#ifndef XOS_NET_PROXY_PROXY_BACKEND_H
#define XOS_NET_PROXY_PROXY_BACKEND_H

#include "../result.h"
#include "proxy-options.h"

#include <functional>

namespace XOS::NetProxy::Detail {

/**
 * @brief Owns the operation which conditionally restores one system proxy change.
 */
using RestoreProxy = std::function<std::error_code()>;

/**
 * @brief Check whether native proxy preferences are accessible to this environment.
 * @return True when the backend can locate its settings.
 */
[[nodiscard]] bool SupportsProxy() noexcept;

/**
 * @brief Apply validated proxy options and record the native state for restoration.
 * @param options Manual proxy settings, borrowed for this call.
 * @return Owned restoration operation or a native error.
 * @throws std::bad_alloc If the snapshot or restoration operation cannot be allocated.
 */
[[nodiscard]] Result<RestoreProxy> ApplyProxy(const ProxyOptions& options);

}  // namespace XOS::NetProxy::Detail

#endif  // XOS_NET_PROXY_PROXY_BACKEND_H
