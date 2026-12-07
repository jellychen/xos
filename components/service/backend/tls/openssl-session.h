/**
 * @file openssl-session.h
 * @brief Declares an OpenSSL session using memory BIOs rather than native sockets.
 */

#ifndef XOS_SERVICE_BACKEND_TLS_OPENSSL_SESSION_H
#define XOS_SERVICE_BACKEND_TLS_OPENSSL_SESSION_H

#include "../../tls-session.h"

#include <memory>

#include <openssl/ssl.h>

namespace XOS::Service::Detail {

/**
 * @brief Drives a server-side OpenSSL state machine without blocking.
 */
class OpenSslSession final : public TlsSession {
public:

    /**
     * @brief Adopt an SSL object whose read and write memory BIOs are already configured.
     * @param ssl Owned TLS state and BIOs.
     */
    explicit OpenSslSession(std::unique_ptr<SSL, decltype(&SSL_free)>&& ssl);

    /**
     * @brief Process newly arrived records and extract any plaintext.
     * @param wire Borrowed ciphertext.
     * @param plain Output plaintext.
     * @param closed Receives the peer's TLS shutdown state.
     * @return False on fatal failure.
     */
    bool Receive(std::string_view wire, std::string& plain, bool& closed) override;

    /**
     * @brief Produce ciphertext for the next transport write.
     * @param plain Pending application bytes, consumed as encrypted.
     * @param wire Output buffer for TLS records.
     * @param closing Request a TLS shutdown after pending application bytes.
     * @return False on fatal failure.
     */
    bool Prepare(std::string& plain, std::string& wire, bool closing) override;

private:

    std::unique_ptr<SSL, decltype(&SSL_free)> ssl_;  ///< TLS object owning both BIOs.
    bool shutdown_sent_ = false;  ///< True once a local close notification is sent.
};

}  // namespace XOS::Service::Detail

#endif  // XOS_SERVICE_BACKEND_TLS_OPENSSL_SESSION_H
