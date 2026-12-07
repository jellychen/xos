/**
 * @file tls-session.h
 * @brief Describes a TLS stream driven exclusively by asynchronous transport bytes.
 */

#ifndef XOS_SERVICE_TLS_SESSION_H
#define XOS_SERVICE_TLS_SESSION_H

#include <string>
#include <string_view>

namespace XOS::Service::Detail {

/**
 * @brief Exchanges ciphertext and plaintext without performing any socket operations.
 */
class TlsSession {
public:

    /**
     * @brief Release the TLS state and its memory queues.
     */
    virtual ~TlsSession() = default;

    /**
     * @brief Determine whether the initial TLS handshake has completed.
     * @return True when the stream can exchange application records.
     */
    [[nodiscard]] virtual bool IsReady() const noexcept = 0;

    /**
     * @brief Advance the handshake and decrypt complete buffered TLS records.
     * @param wire Borrowed bytes received from the transport.
     * @param plain Destination for decrypted records.
     * @param closed Receives true if the peer sent a TLS close notification.
     * @return True unless a fatal TLS failure occurred.
     */
    virtual bool Receive(std::string_view wire, std::string& plain, bool& closed) = 0;

    /**
     * @brief Encrypt a bounded amount of plaintext and drain queued ciphertext.
     * @param plain Queued application output, shortened as the system provider accepts it.
     * @param wire Destination for ciphertext ready for submission.
     * @param closing Send a TLS close notification when all plaintext is handled.
     * @return True unless a fatal TLS failure occurred.
     */
    virtual bool Prepare(std::string& plain, std::string& wire, bool closing) = 0;
};

}  // namespace XOS::Service::Detail

#endif  // XOS_SERVICE_TLS_SESSION_H
