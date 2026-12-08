/**
 * @file live-capture.cc
 * @brief Receives IPv4 datagrams using the native Winsock receive-all interface.
 */

#include "protocol/capture/live-capture.h"
#include "protocol/capture/link.h"
#include "core/error.h"

#include "common/functional/scope-exit.h"
#include <algorithm>
#include <array>
#include <system_error>
#include <utility>

#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <mstcpip.h>

namespace Net::Detail {
namespace {

/**
 * @brief Report a Winsock or IP Helper failure.
 * @param action Operation that failed.
 * @param code Native Windows error code.
 * @throws Error With the operation and error code.
 */
[[noreturn]] void Fail(const char* action, unsigned long code) {
    const std::error_code error(static_cast<int>(code), std::system_category());
    throw Error(
        ErrorKind::TRANSPORT,
        std::string(action) + " (" + std::to_string(code) + "): " + error.message(),
        error);
}

/**
 * @brief Visit one IPv4 address per eligible network adapter.
 * @param visit Function receiving an adapter name and the first IPv4 address on it.
 * @throws Error If IP Helper cannot enumerate network adapters.
 */
template <typename Visitor>
void VisitAdapters(const Visitor& visit) {
    constexpr auto kFlags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST |
                            GAA_FLAG_SKIP_DNS_SERVER | GAA_FLAG_SKIP_FRIENDLY_NAME;
    ULONG size = 15 * 1024;
    for (unsigned attempt = 0; attempt < 4 && size <= 16 * 1024 * 1024; ++attempt) {
        // Use regular allocation alignment so IP Helper can store its native structs here.
        auto       buffer = std::make_unique_for_overwrite<std::uint8_t[]>(size);
        auto*      first  = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.get());
        const auto result = GetAdaptersAddresses(AF_INET, kFlags, nullptr, first, &size);
        if (result == ERROR_BUFFER_OVERFLOW) {
            continue;
        }
        if (result == ERROR_NO_DATA) {
            return;
        }
        if (result != NO_ERROR) {
            Fail("Cannot list capture interfaces", result);
        }
        for (auto* adapter = first; adapter != nullptr; adapter = adapter->Next) {
            for (auto* item = adapter->FirstUnicastAddress; item != nullptr; item = item->Next) {
                const auto& address = item->Address;
                if (address.lpSockaddr != nullptr &&
                    address.iSockaddrLength >= static_cast<int>(sizeof(sockaddr_in)) &&
                    address.lpSockaddr->sa_family == AF_INET) {
                    visit(
                        adapter->AdapterName,
                        *reinterpret_cast<const sockaddr_in*>(address.lpSockaddr));
                    break;
                }
            }
        }
        return;
    }
    Fail("Capture interface list changed during enumeration", ERROR_BUFFER_OVERFLOW);
}

/**
 * @brief Owns a receive-all IPv4 socket and its Winsock startup reference.
 */
class IpCapture final : public LiveCapture {
public:

    /**
     * @brief Adopt an active socket and one reference from WSAStartup.
     * @param socket Nonblocking socket that will be closed on destruction.
     */
    explicit IpCapture(SOCKET socket) noexcept : socket_(socket) {
    }

    /**
     * @brief Close the socket before releasing its Winsock reference.
     */
    ~IpCapture() override {
        closesocket(socket_);
        WSACleanup();
    }

    /**
     * @brief Read a bounded batch of native IPv4 packets without blocking.
     * @return First decoded observation, or an empty result if none was ready.
     * @throws Error If the underlying socket reports a read failure.
     */
    std::optional<CapturedPacket> Read() override {
        for (int scanned = 0; scanned < 64; ++scanned) {
            const auto size = recv(
                socket_,
                reinterpret_cast<char*>(bytes_.data()),
                static_cast<int>(bytes_.size()),
                0);
            if (size == SOCKET_ERROR) {
                const auto code = WSAGetLastError();
                if (code == WSAEWOULDBLOCK) {
                    return std::nullopt;
                }
                if (code == WSAEINTR) {
                    continue;
                }
                Fail("Cannot read IPv4 capture socket", code);
            }

            using namespace std::chrono;
            const auto timestamp =
                duration_cast<microseconds>(system_clock::now().time_since_epoch());
            if (auto packet = DecodeCapturePacket(
                    CaptureLink::IPV4,
                    std::span(bytes_).first(std::min(size, 4096)),
                    static_cast<std::uint32_t>(size),
                    timestamp)) {
                return packet;
            }
        }
        return std::nullopt;
    }

private:

    /**
     * @brief Bound socket and buffer large enough for one complete IPv4 datagram.
     */
    SOCKET                           socket_;
    std::array<std::uint8_t, 65'535> bytes_;
};

}  // namespace

/**
 * @brief Enumerate adapter names with an IPv4 address for receive-all capture.
 * @return Adapter identifiers accepted by OpenLiveCapture.
 * @throws Error If IP Helper cannot enumerate adapters.
 */
std::vector<std::string> ListCaptureInterfaces() {
    std::vector<std::string> names;
    VisitAdapters([&names](const char* name, const sockaddr_in&) { names.emplace_back(name); });
    return names;
}

/**
 * @brief Enable native IP-level reception on one Windows adapter.
 * @param name Adapter identifier returned by ListCaptureInterfaces.
 * @return Owned IPv4 capture socket. Winsock does not expose Ethernet frames here.
 * @throws Error If binding or privileged capture setup fails.
 */
std::unique_ptr<LiveCapture> OpenLiveCapture(const std::string& name) {
    std::optional<sockaddr_in> address;
    VisitAdapters([&](const char* candidate, const sockaddr_in& source) {
        if (name == candidate) {
            address = source;
        }
    });
    if (!address) {
        throw Error(ErrorKind::TRANSPORT, "Capture adapter has no available IPv4 address");
    }

    WSADATA data{};
    if (const auto result = WSAStartup(MAKEWORD(2, 2), &data); result != 0) {
        Fail("Cannot initialize Winsock", result);
    }
    auto       cleanup = XOS::Common::ScopeExit([]() noexcept { WSACleanup(); });
    const auto socket =
        WSASocketW(AF_INET, SOCK_RAW, IPPROTO_IP, nullptr, 0, WSA_FLAG_NO_HANDLE_INHERIT);
    if (socket == INVALID_SOCKET) {
        Fail("Cannot open IPv4 capture socket", WSAGetLastError());
    }
    auto closeOnFailure = XOS::Common::ScopeExit([socket]() noexcept { closesocket(socket); });

    address->sin_port = 0;
    if (bind(socket, reinterpret_cast<const sockaddr*>(&*address), sizeof(sockaddr_in)) != 0) {
        Fail("Cannot bind IPv4 capture socket", WSAGetLastError());
    }
    // IP-level reception leaves the network adapter out of promiscuous mode.
    DWORD mode     = RCVALL_IPLEVEL;
    DWORD returned = 0;
    if (WSAIoctl(
            socket, SIO_RCVALL, &mode, sizeof(mode), nullptr, 0, &returned, nullptr, nullptr) !=
        0) {
        Fail("Cannot enable IPv4 capture", WSAGetLastError());
    }
    u_long nonblocking = 1;
    if (ioctlsocket(socket, FIONBIO, &nonblocking) != 0) {
        Fail("Cannot make IPv4 capture nonblocking", WSAGetLastError());
    }
    auto capture = std::make_unique<IpCapture>(socket);
    closeOnFailure.Release();
    cleanup.Release();
    return capture;
}

}  // namespace Net::Detail
