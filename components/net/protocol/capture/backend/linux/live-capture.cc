/**
 * @file live-capture.cc
 * @brief Reads a Linux interface through an AF_PACKET socket.
 */

#include "protocol/capture/live-capture.h"
#include "protocol/capture/link.h"
#include "core/error.h"

#include <common/functional/scope-exit.h>
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <system_error>

#include <arpa/inet.h>
#include <linux/if_ether.h>
#include <linux/if_packet.h>
#include <net/if.h>
#include <net/if_arp.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

namespace Net::Detail {
namespace {

/**
 * @brief Include the native failure in the public transport error.
 * @param action Operation that failed.
 * @param code Saved errno from the failed call.
 * @throws Error With the operation and system message.
 */
[[noreturn]] void Fail(const char* action, int code) {
    const std::error_code error(code, std::system_category());
    throw Error(ErrorKind::TRANSPORT, std::string(action) + ": " + error.message(), error);
}

/**
 * @brief Owns a nonblocking capture socket bound to one interface.
 */
class PacketSocket final : public LiveCapture {
public:

    /**
     * @brief Take ownership after the socket has been configured and bound.
     * @param socket Native descriptor closed on destruction.
     * @param link Link layout reported by the operating system.
     */
    PacketSocket(int socket, CaptureLink link) noexcept : socket_(socket), link_(link) {
    }

    /**
     * @brief Close the descriptor without ending any other capture.
     */
    ~PacketSocket() override {
        close(socket_);
    }

    /**
     * @brief Decode the first supported ARP or ICMP frame in a bounded nonblocking scan.
     * @return Observation, or empty when the batch has no supported frame.
     * @throws Error If the underlying socket reports a read failure.
     */
    std::optional<CapturedPacket> Read() override {
        using namespace std::chrono;
        std::array<std::uint8_t, 4096> bytes;
        for (int scanned = 0; scanned < 64; ++scanned) {
            iovec       buffer{bytes.data(), bytes.size()};
            sockaddr_ll source{};
            alignas(cmsghdr) std::array<unsigned char, CMSG_SPACE(sizeof(timespec))> control;
            msghdr                                                                   message{};
            message.msg_name       = &source;
            message.msg_namelen    = sizeof(source);
            message.msg_iov        = &buffer;
            message.msg_iovlen     = 1;
            message.msg_control    = control.data();
            message.msg_controllen = control.size();
            const auto wire        = recvmsg(socket_, &message, MSG_TRUNC);
            if (wire < 0) {
                if (errno == EAGAIN || errno == EWOULDBLOCK) {
                    return std::nullopt;
                }
                if (errno == EINTR) {
                    continue;
                }
                Fail("Cannot read packet socket", errno);
            }
            if (source.sll_pkttype == PACKET_OTHERHOST) {
                continue;
            }

            const auto captured = std::min(static_cast<std::size_t>(wire), bytes.size());
            auto       packet   = DecodeCapturePacket(
                link_,
                std::span(bytes).first(captured),
                static_cast<std::uint32_t>(wire),
                microseconds::zero());
            if (packet) {
                const auto* item = CMSG_FIRSTHDR(&message);
                if (item != nullptr && item->cmsg_level == SOL_SOCKET &&
                    item->cmsg_type == SCM_TIMESTAMPNS &&
                    item->cmsg_len >= CMSG_LEN(sizeof(timespec))) {
                    timespec time{};
                    std::memcpy(&time, CMSG_DATA(item), sizeof(time));
                    packet->timestamp_ = seconds(time.tv_sec) +
                                         duration_cast<microseconds>(nanoseconds(time.tv_nsec));
                    return packet;
                }
                packet->timestamp_ =
                    duration_cast<microseconds>(system_clock::now().time_since_epoch());
                return packet;
            }
        }
        return std::nullopt;
    }

private:

    /**
     * @brief Owned descriptor and packet header format of the bound interface.
     */
    int         socket_;
    CaptureLink link_;
};

}  // namespace

/**
 * @brief Enumerate operating system interface names.
 * @return Native names usable by OpenLiveCapture subject to link type and permissions.
 * @throws Error If interface enumeration fails.
 */
std::vector<std::string> ListCaptureInterfaces() {
    auto* list = if_nameindex();
    if (list == nullptr) {
        Fail("Cannot list network interfaces", errno);
    }
    const auto release = XOS::Common::ScopeExit([list]() noexcept { if_freenameindex(list); });
    std::vector<std::string> names;
    for (auto* item = list; item->if_index != 0; ++item) {
        names.emplace_back(item->if_name);
    }
    return names;
}

/**
 * @brief Open and bind AF_PACKET without requesting promiscuous mode.
 * @param name Native Linux interface name.
 * @return Owned socket ready to capture supported link types.
 * @throws Error If the interface or socket is unavailable or the link type is unsupported.
 */
std::unique_ptr<LiveCapture> OpenLiveCapture(const std::string& name) {
    if (name.size() >= IFNAMSIZ) {
        throw Error(ErrorKind::TRANSPORT, "Capture interface name is too long");
    }
    const auto index = if_nametoindex(name.c_str());
    if (index == 0) {
        Fail("Cannot find capture interface", errno);
    }
    // A zero protocol keeps the socket inactive until the interface has been bound.
    const auto socket = ::socket(AF_PACKET, SOCK_RAW | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (socket < 0) {
        Fail("Cannot open packet socket", errno);
    }
    auto closeOnFailure = XOS::Common::ScopeExit([socket]() noexcept { close(socket); });

    ifreq request{};
    std::memcpy(request.ifr_name, name.data(), name.size());
    if (ioctl(socket, SIOCGIFHWADDR, &request) < 0) {
        Fail("Cannot read capture interface link type", errno);
    }

    CaptureLink link;
    switch (request.ifr_hwaddr.sa_family) {
    case ARPHRD_ETHER:
    case ARPHRD_LOOPBACK: link = CaptureLink::ETHERNET; break;
#ifdef ARPHRD_RAWIP
    case ARPHRD_RAWIP:
#endif
    case ARPHRD_NONE: link = CaptureLink::RAW_IP; break;
    default:          throw Error(ErrorKind::TRANSPORT, "Unsupported packet socket link type");
    }

    sockaddr_ll address{};
    address.sll_family   = AF_PACKET;
    address.sll_protocol = htons(ETH_P_ALL);
    address.sll_ifindex  = static_cast<int>(index);
    if (bind(socket, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) < 0) {
        Fail("Cannot bind packet socket", errno);
    }
    // Capture time is available through a control message on kernels supporting this option.
    const int enable = 1;
    static_cast<void>(setsockopt(socket, SOL_SOCKET, SO_TIMESTAMPNS, &enable, sizeof(enable)));

    auto capture = std::make_unique<PacketSocket>(socket, link);
    closeOnFailure.Release();
    return capture;
}

}  // namespace Net::Detail
