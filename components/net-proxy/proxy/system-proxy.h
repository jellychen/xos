/**
 * @file system-proxy.h
 * @brief Applies a temporary system proxy and owns its restoration.
 */

#ifndef XOS_NET_PROXY_SYSTEM_PROXY_H
#define XOS_NET_PROXY_SYSTEM_PROXY_H

#include "../result.h"
#include "proxy-options.h"

#include <cstdint>
#include <functional>
#include <string_view>

namespace XOS::NetProxy {

/**
 * @brief Owns one manual system proxy change.
 * @details Externally serialize access to an object. Call Restore() explicitly to handle errors.
 *          Destruction attempts restoration. A process crash can leave the system setting active.
 */
class SystemProxy final {
public:

    /**
     * @brief Check whether this environment exposes a supported system proxy configuration.
     * @return True when a backend is available. Applying changes can still require authorization.
     */
    [[nodiscard]] static bool IsSupported() noexcept;

    /**
     * @brief Set the desktop HTTP proxy with an empty bypass list.
     * @param host Borrowed ASCII host name or unbracketed IP address.
     * @param port Proxy TCP port from 1 through 65535.
     * @return Owned change or a validation, conflict, permission or native error.
     * @throws std::bad_alloc If address or snapshot storage cannot be allocated.
     */
    [[nodiscard]] static Result<SystemProxy> Apply(std::string_view host, std::uint32_t port);

    /**
     * @brief Set the current desktop proxy and retain its old settings.
     * @param options Address, port and bypass list. Strings are borrowed for this call.
     * @return Owned change or a validation, conflict, permission or native error.
     * @throws std::bad_alloc If snapshot storage cannot be allocated.
     */
    [[nodiscard]] static Result<SystemProxy> Apply(const ProxyOptions& options);

    /**
     * @brief Transfer responsibility for restoration to a new owner.
     * @param other Current owner whose responsibility is transferred.
     */
    SystemProxy(SystemProxy&& other) noexcept;

    /**
     * @brief Attempt to restore the prior configuration when still active.
     */
    ~SystemProxy();

    /**
     * @brief Restore the prior configuration unless the settings were replaced externally.
     * @return Success, state_not_recoverable for superseded settings, or a native error.
     * @details Restoration succeeds idempotently. An ordinary error leaves the change retryable.
     */
    [[nodiscard]] Result<void> Restore() noexcept;

private:

    /**
     * @brief Take ownership of the platform restoration operation.
     * @param restore Owned callback which compares and restores the native configuration.
     */
    explicit SystemProxy(std::function<std::error_code()>&& restore) noexcept;

    /**
     * @brief Operation retained until restoration or an external replacement is observed.
     */
    std::function<std::error_code()> restore_;
};

}  // namespace XOS::NetProxy

#endif  // XOS_NET_PROXY_SYSTEM_PROXY_H
