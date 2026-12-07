/**
 * @file net-proxy-tests.cc
 * @brief Exercises packet accounting and errors without changing host networking.
 */

#include <net-proxy/net-proxy.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string_view>
#include <utility>

#if defined(XOS_NET_PROXY_TEST_POSIX)
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace {

using namespace XOS::NetProxy;
using XOS::Common::Deadline;

/**
 * @brief Small IPv4 datagram used to verify packet boundaries and counting.
 */
constexpr std::array<std::byte, 20> kPacket{
    std::byte{0x45},
    std::byte{0},
    std::byte{0},
    std::byte{20}};

/**
 * @brief Abort the test with a diagnostic when an expectation fails.
 * @param condition Expected result.
 * @param description Failure explanation.
 */
void Expect(bool condition, std::string_view description) {
    if (!condition) {
        std::cerr << description << '\n';
        std::exit(1);
    }
}

/**
 * @brief Supplies deterministic successes and a failed write for portable tests.
 */
class TestDevice final : public PacketDevice {
public:

    /**
     * @brief Return a stable test-device name.
     * @return Name backed by static storage.
     */
    std::string_view GetName() const noexcept override {
        return "test";
    }

    /**
     * @brief Copy a test packet or report a backend buffer error.
     * @param buffer Output storage.
     * @param deadline Unused because this backend does not block.
     * @return Packet length or message_size.
     */
    Result<std::size_t> ReadPacket(std::span<std::byte> buffer, Deadline deadline) noexcept
        override {
        static_cast<void>(deadline);
        if (buffer.size() < kPacket.size()) {
            return Result<std::size_t>::Failure(std::make_error_code(std::errc::message_size));
        }
        std::ranges::copy(kPacket, buffer.begin());
        return Result<std::size_t>::Success(kPacket.size());
    }

    /**
     * @brief Accept the first packet and simulate an unavailable backend thereafter.
     * @param packet Packet presented by the wrapper.
     * @param deadline Unused because this backend does not block.
     * @return Success once, then no_buffer_space.
     */
    Result<void> WritePacket(std::span<const std::byte> packet, Deadline deadline) noexcept
        override {
        static_cast<void>(packet);
        static_cast<void>(deadline);
        return std::exchange(failed_, true)
                   ? Result<void>::Failure(std::make_error_code(std::errc::no_buffer_space))
                   : Result<void>::Success();
    }

private:

    /**
     * @brief Whether the successful write has already occurred.
     */
    bool failed_ = false;
};

/**
 * @brief Exercise packet validation, counters and ownership transfer.
 */
void TestVirtualNetwork() {
    const auto missing = VirtualNetwork::Adopt(nullptr);
    Expect(!missing && missing.GetError() == std::errc::invalid_argument, "accepted null device");

    auto result = VirtualNetwork::Adopt(std::make_unique<TestDevice>());
    Expect(static_cast<bool>(result), "adopt failed");
    auto network = std::move(result).GetValue();
    Expect(network.GetName() == "test", "wrong device name");
    const auto deadline = Deadline::After(std::chrono::milliseconds(0));

    std::array<std::byte, 64> buffer{};
    const auto                received = network.ReadPacket(buffer, deadline);
    Expect(received && received.GetValue() == kPacket.size(), "wrong packet size");
    Expect(std::ranges::equal(kPacket, std::span(buffer).first(kPacket.size())), "wrong packets");

    const auto invalid = network.WritePacket(std::span(kPacket).first<19>(), deadline);
    Expect(!invalid && invalid.GetError() == std::errc::message_size, "invalid packet accepted");
    Expect(static_cast<bool>(network.WritePacket(kPacket, deadline)), "valid write failed");
    const auto blocked = network.WritePacket(kPacket, deadline);
    Expect(!blocked && blocked.GetError() == std::errc::no_buffer_space, "write error was lost");

    const auto stats = network.GetTrafficStats();
    Expect(
        stats.packets_from_system_ == 1 && stats.bytes_from_system_ == 20 &&
            stats.packets_to_system_ == 1 && stats.bytes_to_system_ == 20,
        "failed or invalid packets were counted");
    auto transferred = std::move(network);
    Expect(transferred.GetTrafficStats().packets_from_system_ == 1, "move lost statistics");
    const auto movedFrom = network.ReadPacket(buffer, deadline);
    Expect(
        !movedFrom && movedFrom.GetError() == std::errc::bad_file_descriptor,
        "moved-from device remained usable");

    NetworkOptions bad;
    bad.mtu_              = 1279;
    const auto badOptions = VirtualNetwork::Open(bad);
    Expect(
        !badOptions && badOptions.GetError() == std::errc::invalid_argument,
        "invalid MTU accepted");
    if (!VirtualNetwork::IsSupported()) {
        const auto unsupported = VirtualNetwork::Open();
        Expect(
            !unsupported && unsupported.GetError() == std::errc::operation_not_supported,
            "missing device backend was hidden");
    }
}

/**
 * @brief Check that unsafe or invalid system proxy input is rejected before native changes.
 */
void TestProxyValidation() {
    ProxyOptions options;
    options.host_          = "proxy.local";
    const auto missingPort = SystemProxy::Apply(options);
    Expect(
        !missingPort && missingPort.GetError() == std::errc::invalid_argument,
        "proxy accepted zero port");
    options.port_             = 8080;
    options.bypass_           = {"localhost;*"};
    const auto invalidPattern = SystemProxy::Apply(options);
    Expect(
        !invalidPattern && invalidPattern.GetError() == std::errc::invalid_argument,
        "proxy accepted an embedded rule separator");
    options.host_ = "proxy..local";
    options.bypass_.clear();
    const auto invalidHost = SystemProxy::Apply(options);
    Expect(
        !invalidHost && invalidHost.GetError() == std::errc::invalid_argument,
        "proxy accepted an invalid DNS name");
    static_cast<void>(SystemProxy::IsSupported());
    static_cast<void>(IsCurrentSystemSupported());
}

#if defined(XOS_NET_PROXY_TEST_POSIX)
/**
 * @brief Exercise real nonblocking descriptor I/O over a private packet pair.
 */
void TestDescriptor() {
    std::array<int, 2> sockets{};
    Expect(socketpair(AF_UNIX, SOCK_DGRAM, 0, sockets.data()) == 0, "socketpair failed");
    const auto deadline = Deadline::After(std::chrono::milliseconds(50));
    {
        auto adopted = VirtualNetwork::AdoptDescriptor(sockets[0], "pair");
        Expect(static_cast<bool>(adopted), "descriptor adoption failed");
        auto& network = adopted.GetValue();
        Expect((fcntl(sockets[0], F_GETFD) & FD_CLOEXEC) != 0, "descriptor inherited by children");
        Expect((fcntl(sockets[0], F_GETFL) & O_NONBLOCK) != 0, "descriptor remained blocking");

        std::array<std::byte, 64> buffer{};
        const auto                empty =
            network.ReadPacket(buffer, Deadline::After(std::chrono::milliseconds(2)));
        Expect(!empty && empty.GetError() == std::errc::timed_out, "empty queue did not time out");

        std::array<std::byte, 40> ipv6{std::byte{0x60}};
        Expect(write(sockets[1], ipv6.data(), ipv6.size()) == 40, "writing test packet failed");
        const auto read = network.ReadPacket(buffer, deadline);
        Expect(read && read.GetValue() == 40, "IPv6 descriptor read failed");
        Expect(
            static_cast<bool>(network.WritePacket(kPacket, deadline)), "descriptor write failed");
        Expect(
            recv(sockets[1], buffer.data(), buffer.size(), MSG_DONTWAIT) == 20,
            "peer received incorrect bytes");

        // The IPv6 payload length claims more bytes than this datagram contains.
        ipv6[5] = std::byte{1};
        Expect(
            write(sockets[1], ipv6.data(), ipv6.size()) == 40, "sending truncated packet failed");
        const auto truncated = network.ReadPacket(buffer, deadline);
        Expect(
            !truncated && truncated.GetError() == std::errc::message_size,
            "truncated packet accepted");
        Expect(network.GetTrafficStats().bytes_from_system_ == 40, "bad read changed counters");

        // The header claims 20 bytes, but this datagram has an extra byte beyond the buffer.
        std::array<std::byte, 21> oversized{};
        std::ranges::copy(kPacket, oversized.begin());
        Expect(
            write(sockets[1], oversized.data(), oversized.size()) == 21,
            "sending oversized packet failed");
        const auto oversizedRead = network.ReadPacket(std::span(buffer).first<20>(), deadline);
        Expect(
            !oversizedRead && oversizedRead.GetError() == std::errc::message_size,
            "socket truncation was hidden by the IP header");
        Expect(
            network.GetTrafficStats().bytes_from_system_ == 40, "truncated read changed counters");
    }
    Expect(fcntl(sockets[0], F_GETFD) == -1, "owning descriptor was left open");
    static_cast<void>(close(sockets[1]));

    // Stream descriptors cannot preserve packet boundaries. Failure consumes the descriptor.
    Expect(socketpair(AF_UNIX, SOCK_STREAM, 0, sockets.data()) == 0, "stream pair failed");
    const auto stream = VirtualNetwork::AdoptDescriptor(sockets[0], "invalid");
    Expect(!stream && stream.GetError() == std::errc::wrong_protocol_type, "adopted a stream");
    Expect(fcntl(sockets[0], F_GETFD) == -1, "failed adoption left the descriptor open");
    static_cast<void>(close(sockets[1]));

    Expect(pipe(sockets.data()) == 0, "pipe failed");
    static_cast<void>(close(sockets[0]));
    const auto brokenPipe = VirtualNetwork::AdoptDescriptor(sockets[1], "invalid");
    Expect(
        !brokenPipe && brokenPipe.GetError() == std::errc::wrong_protocol_type, "adopted a pipe");
    Expect(fcntl(sockets[1], F_GETFD) == -1, "rejected pipe descriptor remained open");

    // Where Unix sequenced-packet sockets exist, closing the peer must produce an I/O error.
    if (socketpair(AF_UNIX, SOCK_SEQPACKET, 0, sockets.data()) == 0) {
        auto adopted = VirtualNetwork::AdoptDescriptor(sockets[0], "disconnected");
        static_cast<void>(close(sockets[1]));
        if (!adopted) {
            Expect(
                adopted.GetError() == std::errc::operation_not_supported,
                "failed to configure a sequenced-packet descriptor");
        } else {
            auto&      network = adopted.GetValue();
            const auto written = network.WritePacket(kPacket, deadline);
            Expect(
                !written && network.GetTrafficStats().packets_to_system_ == 0,
                "closed peer recorded a successful send");
        }
    }
}
#endif

}  // namespace

/**
 * @brief Run the portable checks and available isolated descriptor checks.
 * @return Zero when the tests pass.
 */
int main() {
    TestProxyValidation();
    TestVirtualNetwork();
#if defined(XOS_NET_PROXY_TEST_POSIX)
    TestDescriptor();
#endif
    std::cout << "net-proxy tests passed\n";
    return 0;
}
