/**
 * @file system-support.cc
 * @brief Reports the protocols provided by the selected Net backend.
 */

#include "system-support.h"

#if defined(NXR_NET_CURL)
#include "core/curl-support.h"
#endif
#if NXR_NET_HAS_PING && !defined(NXR_NET_NO_IP_PING)
#include "link-probe/system-support.h"
#endif

#include <array>

namespace Net {
namespace {

using XOS::SystemSupport;

/**
 * @brief All public features, including independently selectable TLS schemes.
 */
constexpr std::array kProtocols{
    Protocol::HTTP,    Protocol::HTTPS,        Protocol::WEBSOCKET, Protocol::WSS,   Protocol::DNS,
    Protocol::PING,    Protocol::DHCP,         Protocol::NTP,       Protocol::SNMP,  Protocol::SSDP,
    Protocol::MQTT,    Protocol::MQTTS,        Protocol::FTP,       Protocol::FTPS,  Protocol::SFTP,
    Protocol::SMTP,    Protocol::SMTPS,        Protocol::IMAP,      Protocol::IMAPS, Protocol::POP3,
    Protocol::POP3S,   Protocol::SSH,          Protocol::SMB,       Protocol::ARP,   Protocol::ICMP,
    Protocol::CAPTURE, Protocol::CAPTURE_FILE,
};

#if defined(NXR_NET_CURL)
/**
 * @brief Check the shared reactor prerequisites and an optional curl transfer scheme.
 * @param enabled Whether the protocol was included in this build.
 * @param scheme Lowercase scheme, empty for users of the reactor alone.
 * @return UNSUPPORTED if the protocol or a required library feature is missing.
 */
SystemSupport CurlSupport(bool enabled, std::string_view scheme = {}) noexcept {
    if (!enabled) {
        return SystemSupport::UNSUPPORTED;
    }
    try {
        Detail::RequireAsyncDns();
        if (!scheme.empty() && !Detail::HasCurlProtocol(scheme)) {
            return SystemSupport::UNSUPPORTED;
        }
        return SystemSupport::SUPPORTED;
    } catch (...) {
        return SystemSupport::UNSUPPORTED;
    }
}
#endif

}  // namespace

/**
 * @brief Check the compiled code and its runtime prerequisites for a single protocol.
 * @param protocol Feature requested by the caller.
 * @return Available functionality before OS permission and reachability checks.
 */
SystemSupport GetProtocolSupport(Protocol protocol) noexcept {
    switch (protocol) {
#if defined(NXR_NET_CURL)
    case Protocol::HTTP:      return CurlSupport(NXR_NET_HAS_HTTP, "http");
    case Protocol::HTTPS:     return CurlSupport(NXR_NET_HAS_HTTP, "https");
    case Protocol::WEBSOCKET: return CurlSupport(NXR_NET_HAS_WEBSOCKET, "ws");
    case Protocol::WSS:       return CurlSupport(NXR_NET_HAS_WEBSOCKET, "wss");
    case Protocol::DNS:       return CurlSupport(NXR_NET_HAS_DNS, "https");
    case Protocol::DHCP:      return CurlSupport(NXR_NET_HAS_DHCP);
    case Protocol::NTP:       return CurlSupport(NXR_NET_HAS_NTP);
    case Protocol::SNMP:      return CurlSupport(NXR_NET_HAS_SNMP);
    case Protocol::SSDP:      return CurlSupport(NXR_NET_HAS_SSDP);
    case Protocol::MQTT:      return CurlSupport(NXR_NET_HAS_MQTT, "mqtt");
    case Protocol::MQTTS:     return CurlSupport(NXR_NET_HAS_MQTT, "mqtts");
    case Protocol::FTP:       return CurlSupport(NXR_NET_HAS_FTP, "ftp");
    case Protocol::FTPS:      return CurlSupport(NXR_NET_HAS_FTP, "ftps");
    case Protocol::SFTP:      return CurlSupport(NXR_NET_HAS_SFTP, "sftp");
    case Protocol::SMTP:      return CurlSupport(NXR_NET_HAS_SMTP, "smtp");
    case Protocol::SMTPS:     return CurlSupport(NXR_NET_HAS_SMTP, "smtps");
    case Protocol::IMAP:      return CurlSupport(NXR_NET_HAS_IMAP, "imap");
    case Protocol::IMAPS:     return CurlSupport(NXR_NET_HAS_IMAP, "imaps");
    case Protocol::POP3:      return CurlSupport(NXR_NET_HAS_POP3, "pop3");
    case Protocol::POP3S:     return CurlSupport(NXR_NET_HAS_POP3, "pop3s");
    case Protocol::SSH:       return CurlSupport(NXR_NET_HAS_SSH, "http");
    case Protocol::SMB:       return CurlSupport(NXR_NET_HAS_SMB);
#elif defined(NXR_NET_NATIVE_DOWNLOADS) && NXR_NET_HAS_HTTP
    case Protocol::HTTP:
    case Protocol::HTTPS: return SystemSupport::SUPPORTED;
#endif
#if NXR_NET_HAS_PING
    case Protocol::PING: {
        /*
         * A watch can still check HTTP endpoints when IP probes are unavailable.
         */
#if defined(NXR_NET_NO_IP_PING)
        constexpr bool ip = false;
#else
        const bool ip = XOS::LinkProbe::IsCurrentSystemSupported() == SystemSupport::SUPPORTED;
#endif
        const bool http  = GetProtocolSupport(Protocol::HTTP) == SystemSupport::SUPPORTED;
        const bool https = GetProtocolSupport(Protocol::HTTPS) == SystemSupport::SUPPORTED;
        if (ip && http && https) {
            return SystemSupport::SUPPORTED;
        }
        return ip || http || https ? SystemSupport::PARTIALLY_SUPPORTED
                                   : SystemSupport::UNSUPPORTED;
    }
#endif
#if NXR_NET_HAS_ARP
    case Protocol::ARP: return SystemSupport::SUPPORTED;
#endif
#if NXR_NET_HAS_ICMP
    case Protocol::ICMP: return SystemSupport::SUPPORTED;
#endif
#if defined(NXR_NET_LIVE_CAPTURE)
    case Protocol::CAPTURE: return SystemSupport::SUPPORTED;
#endif
#if NXR_NET_HAS_CAPTURE
    case Protocol::CAPTURE_FILE: return SystemSupport::SUPPORTED;
#endif
    default: return SystemSupport::UNSUPPORTED;
    }
}

/**
 * @brief Classify the build using exactly the same checks as individual queries.
 * @return UNSUPPORTED for an empty build, SUPPORTED for all features, otherwise partial.
 */
SystemSupport IsCurrentSystemSupported() noexcept {
    bool any = false;
    bool all = true;
    for (const auto protocol : kProtocols) {
        const auto support = GetProtocolSupport(protocol);
        any |= support != SystemSupport::UNSUPPORTED;
        all &= support == SystemSupport::SUPPORTED;
        if (any && !all) {
            return SystemSupport::PARTIALLY_SUPPORTED;
        }
    }
    return any ? SystemSupport::SUPPORTED : SystemSupport::UNSUPPORTED;
}

}  // namespace Net
