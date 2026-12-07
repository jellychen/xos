/**
 * @file system-support.cc
 * @brief Reports service and protocol support for the compiled backend.
 */

#include "system-support.h"
#include "service.h"

#include <array>
#include <cstddef>

namespace XOS::Service {
namespace {

/**
 * @brief Check whether the compiled backend can provide a listener protocol.
 * @param protocol Requested listener, including any security requirement.
 * @return True when the build and system provide the protocol.
 */
bool SupportsProtocol([[maybe_unused]] Protocol protocol) noexcept {
#if defined(XOS_SERVICE_NATIVE)
    bool nativeSecurity = true;
#if defined(__APPLE__)
    if (__builtin_available(macOS 15, iOS 18, tvOS 18, watchOS 11, visionOS 2, *)) {
        nativeSecurity = true;
    } else {
        nativeSecurity = false;
    }
#endif
    const bool tls = nativeSecurity && XOS_SERVICE_NATIVE_TLS;
    const bool ssh = nativeSecurity && XOS_SERVICE_NATIVE_SSH;

    switch (protocol) {
    case Protocol::HTTP:      return XOS_SERVICE_HTTP;
    case Protocol::HTTPS:     return XOS_SERVICE_HTTP && tls;
    case Protocol::WEBSOCKET: return XOS_SERVICE_WEBSOCKET;
    case Protocol::WSS:       return XOS_SERVICE_WEBSOCKET && tls;
    case Protocol::DNS:       return XOS_SERVICE_DNS;
    case Protocol::NTP:       return XOS_SERVICE_NTP;
    case Protocol::MQTT:      return XOS_SERVICE_MQTT;
    case Protocol::SMTP:      return XOS_SERVICE_SMTP;
    case Protocol::SMTPS:     return XOS_SERVICE_SMTP && tls;
    case Protocol::IMAP:      return XOS_SERVICE_IMAP;
    case Protocol::IMAPS:     return XOS_SERVICE_IMAP && tls;
    case Protocol::POP3:      return XOS_SERVICE_POP3;
    case Protocol::POP3S:     return XOS_SERVICE_POP3 && tls;
    case Protocol::SSH:       return XOS_SERVICE_SSH && ssh;
    case Protocol::SFTP:      return XOS_SERVICE_SFTP && ssh;
    }
#endif
    return false;
}

}  // namespace

/**
 * @brief Classify system support across the public listener protocols.
 * @return Full support when all protocols are available, partial for a subset, or unsupported.
 */
SystemSupport IsCurrentSystemSupported() noexcept {
    // Count each listener variant because plain and secure transports can differ.
    constexpr std::array protocols{
        Protocol::HTTP, Protocol::HTTPS, Protocol::WEBSOCKET, Protocol::WSS,
        Protocol::DNS,  Protocol::NTP,   Protocol::MQTT,      Protocol::SMTP,
        Protocol::SMTPS, Protocol::IMAP, Protocol::IMAPS,    Protocol::POP3,
        Protocol::POP3S, Protocol::SSH,  Protocol::SFTP,
    };
    std::size_t supportedCount = 0;
    for (const Protocol protocol : protocols) {
        if (SupportsProtocol(protocol)) {
            ++supportedCount;
        }
    }
    if (supportedCount == 0) {
        return SystemSupport::UNSUPPORTED;
    }
    if (supportedCount == protocols.size()) {
        return SystemSupport::SUPPORTED;
    }
    return SystemSupport::PARTIALLY_SUPPORTED;
}

/**
 * @brief Query protocol availability without opening a listening socket.
 * @param protocol Requested listener, including any security requirement.
 * @return True when the initialized backend can provide the protocol.
 */
bool EventLoop::Supports(Protocol protocol) const noexcept {
    return IsSupported() && SupportsProtocol(protocol);
}

}  // namespace XOS::Service
