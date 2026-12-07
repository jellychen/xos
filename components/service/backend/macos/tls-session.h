/**
 * @file tls-session.h
 * @brief Drives Apple Secure Transport using event-loop-owned byte buffers.
 */

#ifndef XOS_SERVICE_BACKEND_MACOS_TLS_SESSION_H
#define XOS_SERVICE_BACKEND_MACOS_TLS_SESSION_H

#include "../../detail/tls-session.h"

#include <Security/SecureTransport.h>

namespace XOS::Service::Detail {

/**
 * @brief Owns an Apple TLS session with nonblocking memory callbacks.
 */
class AppleTlsSession final : public TlsSession {
public:

    /**
     * @brief Set up a TLS 1.2 server and borrow a configured identity chain.
     * @param identity Server identity followed by intermediate certificates.
     */
    explicit AppleTlsSession(CFArrayRef identity);

    /**
     * @brief Release the system TLS context.
     */
    ~AppleTlsSession() override;

    /**
     * @brief Determine whether initialization succeeded.
     * @return True when a usable TLS context exists.
     */
    [[nodiscard]] bool IsValid() const noexcept;

    /**
     * @brief Check whether application records can be exchanged.
     * @return True after the initial handshake.
     */
    [[nodiscard]] bool IsReady() const noexcept override;

    /**
     * @brief Process received encrypted records.
     * @param wire Additional ciphertext.
     * @param plain Output cleartext.
     * @param closed Output TLS close notification.
     * @return False when the TLS peer or records failed validation.
     */
    bool Receive(std::string_view wire, std::string& plain, bool& closed) override;

    /**
     * @brief Encrypt queued application data without performing socket I/O.
     * @param plain Pending application data, consumed on success.
     * @param wire Output ciphertext.
     * @param closing Send a close notification after the final record.
     * @return False if the TLS operation failed.
     */
    bool Prepare(std::string& plain, std::string& wire, bool closing) override;

private:

    /**
     * @brief Supply ciphertext from the session's in-memory queue.
     * @param connection Opaque pointer to this stable session.
     * @param data Destination buffer.
     * @param size In/out requested and supplied byte count.
     * @return Apple TLS transport status.
     */
    static OSStatus Read(SSLConnectionRef connection, void* data, std::size_t* size) noexcept;

    /**
     * @brief Collect TLS records into the outgoing queue.
     * @param connection Opaque pointer to this stable session.
     * @param data Borrowed TLS record data.
     * @param size In/out requested and accepted byte count.
     * @return Apple TLS transport status.
     */
    static OSStatus
    Write(SSLConnectionRef connection, const void* data, std::size_t* size) noexcept;

    /**
     * @brief Owned TLS state.
     */
    SSLContextRef context_ = nullptr;
    /**
     * @brief Unconsumed ciphertext.
     */
    std::string input_;
    /**
     * @brief Generated ciphertext awaiting a transport write.
     */
    std::string output_;
    /**
     * @brief Current read position.
     */
    std::size_t offset_ = 0;
    /**
     * @brief True after the TLS handshake.
     */
    bool ready_ = false;
    /**
     * @brief True after sending close_notify.
     */
    bool closed_ = false;
};

}  // namespace XOS::Service::Detail

#endif  // XOS_SERVICE_BACKEND_MACOS_TLS_SESSION_H
