/**
 * @file system-support-test.cc
 * @brief Checks the public Net capability contract without making network requests.
 */

#if defined(_WIN32)
// Net public headers must work even when Win32 min/max macros are already visible.
#include <windows.h>
#endif
#include <net/net.h>

#include <array>
#include <cstdio>

#if NXR_NET_HAS_WEBSOCKET
#include <chrono>
#include <future>
#include <thread>
#endif

namespace {

using Net::GetProtocolSupport;
using Net::Protocol;
using XOS::SystemSupport;

/**
 * @brief Enabled clients and their plain and secure transport variants.
 */
constexpr std::array kEnabled{
    NXR_NET_HAS_HTTP, NXR_NET_HAS_HTTP,    NXR_NET_HAS_WEBSOCKET, NXR_NET_HAS_WEBSOCKET,
    NXR_NET_HAS_DNS,  NXR_NET_HAS_PING,    NXR_NET_HAS_DHCP,      NXR_NET_HAS_NTP,
    NXR_NET_HAS_SNMP, NXR_NET_HAS_SSDP,    NXR_NET_HAS_MQTT,      NXR_NET_HAS_MQTT,
    NXR_NET_HAS_FTP,  NXR_NET_HAS_FTP,     NXR_NET_HAS_SFTP,      NXR_NET_HAS_SMTP,
    NXR_NET_HAS_SMTP, NXR_NET_HAS_IMAP,    NXR_NET_HAS_IMAP,      NXR_NET_HAS_POP3,
    NXR_NET_HAS_POP3, NXR_NET_HAS_SSH,     NXR_NET_HAS_SMB,       NXR_NET_HAS_ARP,
    NXR_NET_HAS_ICMP, NXR_NET_HAS_CAPTURE, NXR_NET_HAS_CAPTURE,
};

static_assert(kEnabled.size() == static_cast<unsigned>(Protocol::CAPTURE_FILE) + 1);

#if NXR_NET_HAS_WEBSOCKET
/**
 * @brief Check a failed operation without accepting transport errors as a substitute.
 * @param failure Exception delivered by the client.
 * @return True only for a missing backend capability.
 */
bool IsUnsupported(const std::exception_ptr& failure) {
    if (!failure) {
        return false;
    }
    try {
        std::rethrow_exception(failure);
    } catch (const Net::Error& error) {
        return error.Kind() == Net::ErrorKind::UNSUPPORTED;
    } catch (...) {
        return false;
    }
}

/**
 * @brief Bound the wait for either a handshake or a callback acknowledgment.
 * @param result Future returned by the client.
 * @return True when the operation settled with UNSUPPORTED.
 */
bool RejectsUpgrade(std::future<void> result) {
    if (result.wait_for(std::chrono::seconds(5)) != std::future_status::ready) {
        return false;
    }
    try {
        result.get();
        return false;
    } catch (...) {
        return IsUnsupported(std::current_exception());
    }
}

/**
 * @brief Verify all WebSocket completion styles with an incompatible external SDK.
 * @param url Loopback URL whose scheme is known to be unavailable.
 * @return True if each operation reports the same error and no session was opened.
 */
bool TestMissingWebSocket(std::string_view url) {
    Net::WebSocketClient socket;
    try {
        socket.Connect(url);
        return false;
    } catch (...) {
        if (!IsUnsupported(std::current_exception())) {
            return false;
        }
    }
    if (!RejectsUpgrade(socket.ConnectAsync(url))) {
        return false;
    }

    /*
     * The acknowledgment must outlive callback execution, including on failure.
     */
    const auto caller    = std::this_thread::get_id();
    auto       delivered = std::make_shared<std::promise<bool>>();
    auto       observed  = delivered->get_future();
    auto done = socket.ConnectWithCallback(url, [caller, delivered](std::exception_ptr error) {
        delivered->set_value(std::this_thread::get_id() != caller && IsUnsupported(error));
    });
    return RejectsUpgrade(std::move(done)) &&
           observed.wait_for(std::chrono::seconds(0)) == std::future_status::ready &&
           observed.get() && !socket.IsOpen();
}
#endif

}  // namespace

/**
 * @brief Verify the aggregate, per-protocol and disabled-backend results.
 * @return Zero on success, otherwise the failed check's diagnostic code.
 */
int main() {
    bool any = false;
    bool all = true;
    for (unsigned index = 0; index < kEnabled.size(); ++index) {
        const auto protocol = static_cast<Protocol>(index);
        const auto result   = GetProtocolSupport(protocol);
        if (!kEnabled[index] && result != SystemSupport::UNSUPPORTED) {
            std::printf("Disabled feature %u reported support\n", index);
            return 1;
        }
#if defined(NXR_NET_TEST_MANAGED)
        if (kEnabled[index] && result == SystemSupport::UNSUPPORTED) {
            std::printf("Managed backend is missing feature %u\n", index);
            return 2;
        }
#endif
        any |= result != SystemSupport::UNSUPPORTED;
        all &= result == SystemSupport::SUPPORTED;
    }
    const auto expected = all   ? SystemSupport::SUPPORTED
                          : any ? SystemSupport::PARTIALLY_SUPPORTED
                                : SystemSupport::UNSUPPORTED;
    if (Net::IsCurrentSystemSupported() != expected ||
        GetProtocolSupport(static_cast<Protocol>(999)) != SystemSupport::UNSUPPORTED) {
        return 3;
    }
#if defined(NXR_NET_TEST_UNSUPPORTED)
    if (any) {
        return 4;
    }
#elif defined(NXR_NET_NATIVE_DOWNLOADS)
    if (GetProtocolSupport(Protocol::WEBSOCKET) != SystemSupport::UNSUPPORTED ||
        GetProtocolSupport(Protocol::WSS) != SystemSupport::UNSUPPORTED ||
        (NXR_NET_HAS_HTTP && GetProtocolSupport(Protocol::HTTPS) != SystemSupport::SUPPORTED)) {
        return 5;
    }
#endif
#if NXR_NET_HAS_WEBSOCKET
    if ((GetProtocolSupport(Protocol::WEBSOCKET) == SystemSupport::UNSUPPORTED &&
         !TestMissingWebSocket("ws://127.0.0.1:1/")) ||
        (GetProtocolSupport(Protocol::WSS) == SystemSupport::UNSUPPORTED &&
         !TestMissingWebSocket("wss://127.0.0.1:1/"))) {
        return 6;
    }
#endif
    std::puts(all ? "Net supported" : any ? "Net partially supported" : "Net unsupported");
    return 0;
}
