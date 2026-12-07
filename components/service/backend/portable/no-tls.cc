/**
 * @file no-tls.cc
 * @brief Reports that TLS is unavailable when the target lacks a configured system provider.
 */

#include "../../detail/tls-context.h"

namespace XOS::Service::Detail {

/**
 * @brief Report that TLS was disabled for this target.
 * @param options Unused credential paths.
 * @param error Receives operation_not_supported.
 * @return Null TLS context.
 */
std::unique_ptr<TlsContext> MakeTls(const TlsOptions& /*options*/, std::error_code& error) {
    error = std::make_error_code(std::errc::operation_not_supported);
    return {};
}

}  // namespace XOS::Service::Detail
