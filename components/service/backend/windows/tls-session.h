/**
 * @file tls-session.h
 * @brief Declares nonblocking TLS records backed by Windows Schannel.
 */

#ifndef XOS_SERVICE_BACKEND_WINDOWS_TLS_SESSION_H
#define XOS_SERVICE_BACKEND_WINDOWS_TLS_SESSION_H

#include "../../detail/tls-session.h"

#ifndef SECURITY_WIN32
#define SECURITY_WIN32
#endif
#include <windows.h>
#include <security.h>
#include <schannel.h>

namespace XOS::Service::Detail {

/**
 * @brief Adapts Windows Schannel tokens to transport-owned memory buffers.
 */
class SchannelSession final : public TlsSession {
public:

    /**
     * @brief Borrow the listener credentials for the lifetime of this session.
     * @param credentials Native inbound credentials.
     */
    explicit SchannelSession(CredHandle& credentials);

    /**
     * @brief Release native record state.
     */
    ~SchannelSession() override;

    /**
     * @brief Query handshake readiness.
     * @return True once stream sizes and negotiated TLS parameters are known.
     */
    bool IsReady() const noexcept override;

    /**
     * @brief Consume ciphertext without reading a native socket.
     * @param wire Borrowed new ciphertext.
     * @param plain Output application data.
     * @param closed Output TLS peer close indication.
     * @return True on success or partial input.
     */
    bool Receive(std::string_view wire, std::string& plain, bool& closed) override;

    /**
     * @brief Encrypt a bounded batch of queued application bytes.
     * @param plain Pending plaintext, consumed when encrypted.
     * @param wire Outgoing TLS records.
     * @param closing Request a TLS close notification after pending plaintext.
     * @return True when TLS remains usable.
     */
    bool Prepare(std::string& plain, std::string& wire, bool closing) override;

private:

    /**
     * @brief Feed one handshake or shutdown step to SSPI.
     * @param input Borrowed Schannel input tokens, null for a shutdown token.
     * @param output Destination for generated TLS records.
     * @return Native Schannel status.
     */
    SECURITY_STATUS Token(SecBufferDesc* input, std::string& output);

    /**
     * @brief Listener-owned inbound credentials.
     */
    CredHandle& credentials_;
    /**
     * @brief Per-session security context.
     */
    CtxtHandle context_;
    /**
     * @brief Negotiated record framing sizes.
     */
    SecPkgContext_StreamSizes sizes_{};
    /**
     * @brief Incomplete ciphertext.
     */
    std::string input_;
    /**
     * @brief Handshake output waiting for a native write.
     */
    std::string output_;
    /**
     * @brief Whether the initial handshake completed.
     */
    bool ready_ = false;
    /**
     * @brief Whether a local close notification was produced.
     */
    bool shutdown_ = false;
};

}  // namespace XOS::Service::Detail

#endif  // XOS_SERVICE_BACKEND_WINDOWS_TLS_SESSION_H
