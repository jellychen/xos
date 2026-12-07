/**
 * @file tls-context.h
 * @brief Declares the listener-level TLS context and session factory.
 */

#ifndef XOS_SERVICE_TLS_CONTEXT_H
#define XOS_SERVICE_TLS_CONTEXT_H

#include "tls-options.h"
#include "tls-session.h"

#include <memory>
#include <system_error>

namespace XOS::Service::Detail {

/**
 * @brief Retains the configured certificate and TLS policy for all accepted sessions.
 */
class TlsContext {
public:

    /**
     * @brief Release the TLS configuration.
     */
    virtual ~TlsContext() = default;

    /**
     * @brief Create a new server session for an accepted TCP stream.
     * @return Owned TLS state or null if allocation failed inside the TLS library.
     */
    [[nodiscard]] virtual std::unique_ptr<TlsSession> Start() const = 0;
};

/**
 * @brief Load a PEM certificate chain and matching private key.
 * @param options Local files used to configure TLS.
 * @param error Receives a file, credential or backend-availability error.
 * @return Owned TLS context or null on failure.
 */
[[nodiscard]] std::unique_ptr<TlsContext> MakeTls(
    const TlsOptions& options,
    std::error_code&  error);

}  // namespace XOS::Service::Detail

#endif  // XOS_SERVICE_TLS_CONTEXT_H
