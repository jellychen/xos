/**
 * @file system-proxy.cc
 * @brief Validates proxy options and manages the lifetime of the native configuration.
 */

#include "system-proxy.h"

#include "proxy-backend.h"

#include "common/functional/scope-exit.h"

#include <algorithm>
#include <atomic>
#include <limits>
#include <new>
#include <string>
#include <string_view>
#include <utility>

namespace XOS::NetProxy {
namespace {

/**
 * @brief Allows only one live proxy owner in this process.
 */
std::atomic_flag kProxyActive;

/**
 * @brief Maximum length of an ASCII proxy host or bypass rule.
 */
constexpr std::size_t kMaximumHostLength = 253;

/**
 * @brief Check a printable ASCII network name character.
 * @param character Byte from a host name or bypass pattern.
 * @return True for an ASCII letter or digit.
 */
bool IsAsciiAlphanumeric(char character) noexcept {
    return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
           (character >= '0' && character <= '9');
}

/**
 * @brief Check a DNS name or the permitted spelling of a numeric IPv6 address.
 * @param host ASCII text to check. Native backends check IPv6 syntax before writing settings.
 * @return True when the host meets the spelling and DNS label limits.
 */
bool IsHost(std::string_view host) noexcept {
    if (host.find(':') != std::string_view::npos) {
        return std::all_of(host.begin(), host.end(), [](char character) {
            return std::string_view("0123456789abcdefABCDEF:.").find(character) !=
                   std::string_view::npos;
        });
    }

    // A final dot denotes an absolute DNS name. Empty interior labels are invalid.
    if (host.back() == '.') {
        host.remove_suffix(1);
    }
    while (!host.empty()) {
        const auto separator = host.find('.');
        const auto label     = host.substr(0, separator);
        if (label.empty() || label.size() > 63 || !IsAsciiAlphanumeric(label.front()) ||
            !IsAsciiAlphanumeric(label.back()) ||
            !std::all_of(label.begin(), label.end(), [](char character) {
                return IsAsciiAlphanumeric(character) || character == '-';
            })) {
            return false;
        }
        if (separator == std::string_view::npos) {
            return true;
        }
        host.remove_prefix(separator + 1);
    }
    return false;
}

/**
 * @brief Validate the strings before handing them to native proxy settings.
 * @param options Settings provided by the caller.
 * @return True for a manual proxy endpoint and portable bypass entries.
 */
bool IsValid(const ProxyOptions& options) noexcept {
    // Exclude policy delimiters which could change the meaning of native proxy strings.
    if (options.host_.empty() || options.host_.size() > kMaximumHostLength || options.port_ == 0 ||
        options.bypass_.size() > 256) {
        return false;
    }
    if (!IsHost(options.host_)) {
        return false;
    }

    // Each entry is one native bypass rule. The Windows delimiter is a semicolon.
    return std::all_of(options.bypass_.begin(), options.bypass_.end(), [](const std::string& rule) {
        return !rule.empty() && rule.size() <= kMaximumHostLength &&
               std::all_of(rule.begin(), rule.end(), [](char character) {
                   return IsAsciiAlphanumeric(character) ||
                          std::string_view("-._:*<>").find(character) != std::string_view::npos;
               });
    });
}

}  // namespace

/**
 * @brief Query availability of the compiled desktop backend.
 * @return True when the environment exposes that backend.
 */
bool SystemProxy::IsSupported() noexcept {
    return Detail::SupportsProxy();
}

/**
 * @brief Apply an HTTP proxy endpoint using the common validation and restoration path.
 * @param host Borrowed address of the proxy.
 * @param port Proxy TCP port from 1 through 65535.
 * @return Owned change or a validation, conflict, permission or native error.
 * @throws std::bad_alloc If address or snapshot bookkeeping cannot be allocated.
 */
Result<SystemProxy> SystemProxy::Apply(std::string_view host, std::uint32_t port) {
    // Validate before allocating address storage or narrowing the port to its native width.
    if (host.empty() || host.size() > kMaximumHostLength || port == 0 ||
        port > std::numeric_limits<std::uint16_t>::max()) {
        return Result<SystemProxy>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    return Apply(
        {.host_ = std::string(host), .port_ = static_cast<std::uint16_t>(port), .bypass_ = {}});
}

/**
 * @brief Validate and apply a manual proxy.
 * @param options Endpoint and native bypass patterns.
 * @return Owner of restoration on success, or an error before taking ownership.
 * @throws std::bad_alloc If native snapshot bookkeeping cannot be allocated.
 */
Result<SystemProxy> SystemProxy::Apply(const ProxyOptions& options) {
    if (!IsValid(options)) {
        return Result<SystemProxy>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    if (kProxyActive.test_and_set()) {
        return Result<SystemProxy>::Failure(
            std::make_error_code(std::errc::device_or_resource_busy));
    }
    Common::ScopeExit releaseOnFailure([]() noexcept { kProxyActive.clear(); });
    // The backend allocates its restoration state before touching system settings.
    auto result = Detail::ApplyProxy(options);
    if (!result) {
        return Result<SystemProxy>::Failure(result.GetError());
    }
    releaseOnFailure.Release();
    return Result<SystemProxy>::Success(SystemProxy(std::move(result).GetValue()));
}

/**
 * @brief Own a previously prepared native restoration operation.
 * @param restore Operation transferred into this handle.
 */
SystemProxy::SystemProxy(Detail::RestoreProxy&& restore) noexcept : restore_(std::move(restore)) {
}

/**
 * @brief Move the restoration operation out of another handle.
 * @param other Previous owner of the configuration change.
 */
SystemProxy::SystemProxy(SystemProxy&& other) noexcept
    : restore_(std::exchange(other.restore_, {})) {
}

/**
 * @brief Attempt restoration before releasing the owned state.
 */
SystemProxy::~SystemProxy() {
    static_cast<void>(Restore());
    if (restore_) {
        kProxyActive.clear();
    }
}

/**
 * @brief Restore the configuration while the applied settings still match.
 * @return Success, a conflict from an external change, or an error suitable for retry.
 */
Result<void> SystemProxy::Restore() noexcept {
    if (!restore_) {
        return Result<void>::Success();
    }
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    try {
#endif
        const auto error = restore_();
        if (!error || error == std::errc::state_not_recoverable) {
            restore_ = {};
            kProxyActive.clear();
        }
        return error ? Result<void>::Failure(error) : Result<void>::Success();
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    } catch (const std::bad_alloc&) {
        return Result<void>::Failure(std::make_error_code(std::errc::not_enough_memory));
    } catch (const std::system_error& error) {
        return Result<void>::Failure(error.code());
    }
#endif
}

}  // namespace XOS::NetProxy
