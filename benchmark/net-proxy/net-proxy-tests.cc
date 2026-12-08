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
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#endif

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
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
     * @brief Set the packet returned by reads.
     * @param packet Borrowed immutable data that outlives the device.
     * @param readiness Optional borrowed Windows test event.
     */
    explicit TestDevice(
        std::span<const std::byte> packet    = kPacket,
        std::intptr_t              readiness = -1) noexcept
        : packet_(packet), readiness_(readiness) {
    }

    /**
     * @brief Report the optional Windows test event supplied by the caller.
     * @param write Select the direction that has no readiness event.
     * @return Borrowed read event, or -1.
     */
    std::intptr_t GetReadinessSource(bool write) const noexcept override {
        return write ? -1 : readiness_;
    }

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
#if defined(_WIN32)
        if (readiness_ != -1 &&
            WaitForSingleObject(reinterpret_cast<HANDLE>(readiness_), 0) != WAIT_OBJECT_0) {
            return Result<std::size_t>::Failure(std::make_error_code(std::errc::timed_out));
        }
#endif
        if (buffer.size() < packet_.size()) {
            return Result<std::size_t>::Failure(std::make_error_code(std::errc::message_size));
        }
        std::ranges::copy(packet_, buffer.begin());
        return Result<std::size_t>::Success(packet_.size());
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
     * @brief Borrowed input for every read.
     */
    std::span<const std::byte> packet_;

    /**
     * @brief Native test event, when a fixture exercises Windows dispatch.
     */
    std::intptr_t readiness_;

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
 * @brief Exercise the simplified calls with the largest supported IPv6 packet.
 */
void TestPacketView() {
    // IPv6 stores a 65535-byte payload length separately from its 40-byte base header.
    // Keep both maximum-size buffers off the stack on small-stack hosts such as WASI.
    auto packet  = std::make_unique<PacketBuffer>();
    (*packet)[0] = std::byte{0x60};
    (*packet)[4] = std::byte{0xff};
    (*packet)[5] = std::byte{0xff};
    auto opened  = VirtualNetwork::Adopt(std::make_unique<TestDevice>(*packet));
    Expect(static_cast<bool>(opened), "maximum-length packet device adoption failed");
    auto& network = opened.GetValue();

    auto       buffer   = std::make_unique<PacketBuffer>();
    const auto tooSmall = network.ReadPacketView(std::span(*buffer).first(buffer->size() - 1));
    Expect(!tooSmall && tooSmall.GetError() == std::errc::message_size, "view lost read error");
    const auto received = network.ReadPacketView(*buffer);
    Expect(
        received && received.GetValue().data() == buffer->data() &&
            std::ranges::equal(received.GetValue(), *packet),
        "view did not point to the received IPv6 packet");
    Expect(static_cast<bool>(network.WritePacket(received.GetValue())), "default write failed");
    const auto stats = network.GetTrafficStats();
    Expect(
        stats.packets_from_system_ == 1 && stats.bytes_from_system_ == packet->size() &&
            stats.packets_to_system_ == 1 && stats.bytes_to_system_ == packet->size(),
        "view counted incorrect traffic");
}

/**
 * @brief Exercise portable batches, their bounds and errors after partial progress.
 */
void TestPacketBatch() {
    auto opened = VirtualNetwork::Adopt(std::make_unique<TestDevice>());
    Expect(static_cast<bool>(opened), "batch device adoption failed");
    auto& network = opened.GetValue();

    // Reuse separate destination storage and verify the unprocessed slot is untouched.
    std::array<std::array<std::byte, 64>, kMaximumPacketBatchSize + 1> buffers;
    std::array<PacketReadSlot, buffers.size()>                         slots;
    for (std::size_t index = 0; index < slots.size(); ++index) {
        slots[index].buffer_ = buffers[index];
    }
    const auto emptyRead  = network.ReadPackets({});
    const auto emptyWrite = network.WritePackets({});
    Expect(
        emptyRead && emptyRead.GetValue() == 0 && emptyWrite.packets_written_ == 0 &&
            !emptyWrite.error_,
        "empty batch was not a no-op");
    const auto received = network.ReadPackets(slots);
    Expect(received && received.GetValue() == kMaximumPacketBatchSize, "wrong batch size limit");
    for (const auto& slot : std::span(slots).first(received.GetValue())) {
        Expect(
            std::ranges::equal(slot.GetPacket(), kPacket), "batch read returned incorrect bytes");
    }
    Expect(slots.back().GetPacket().empty(), "batch modified a slot beyond its limit");

    const std::array<PacketView, 2> invalid{kPacket, PacketView(kPacket).first(19)};
    const auto                      rejected = network.WritePackets(invalid);
    Expect(
        rejected.packets_written_ == 0 && rejected.error_ == std::errc::message_size,
        "batch sent packets before validating all inputs");
    const std::array<PacketView, 2> valid{kPacket, kPacket};
    const auto                      partial = network.WritePackets(valid);
    Expect(
        partial.packets_written_ == 1 && partial.error_ == std::errc::no_buffer_space,
        "batch lost the successfully written prefix or the backend error");
    const auto stats = network.GetTrafficStats();
    Expect(
        stats.packets_from_system_ == kMaximumPacketBatchSize &&
            stats.bytes_from_system_ == kMaximumPacketBatchSize * kPacket.size() &&
            stats.packets_to_system_ == 1 && stats.bytes_to_system_ == kPacket.size(),
        "batch statistics included unsent or invalid packets");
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
    const auto outOfRangePort = SystemProxy::Apply("proxy.local", 65537);
    Expect(
        !outOfRangePort && outOfRangePort.GetError() == std::errc::invalid_argument,
        "shortcut silently narrowed a port outside the allowed range");
    const auto emptyHost = SystemProxy::Apply("", 8080);
    Expect(
        !emptyHost && emptyHost.GetError() == std::errc::invalid_argument,
        "shortcut accepted an empty proxy host");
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
 * @brief Exercise split-phase dispatch, independent deadlines, cancellation and fd ownership.
 */
void TestAsyncDescriptor() {
    std::array<int, 2> sockets{};
    Expect(socketpair(AF_UNIX, SOCK_DGRAM, 0, sockets.data()) == 0, "async socketpair failed");
    {
        auto opened = AsyncVirtualNetwork::AdoptDescriptor(sockets[0]);
        Expect(static_cast<bool>(opened), "async descriptor adoption failed");
        auto&                           channel = opened.GetValue();
        std::array<std::byte, 64>       storage{};
        std::array<PacketReadSlot, 1>   slots{{{.buffer_ = storage}}};
        const std::array<PacketView, 1> packets{kPacket};
        Expect(static_cast<bool>(channel.SubmitRead(slots)), "async read submission failed");
        const auto duplicate = channel.SubmitRead(slots);
        Expect(
            !duplicate && duplicate.GetError() == std::errc::device_or_resource_busy,
            "async channel lost an existing read");
        const auto idle = channel.Dispatch(Deadline::After(std::chrono::milliseconds(3)));
        Expect(!idle.read_ && !idle.write_, "dispatch expiry altered the read deadline");
        Expect(
            write(sockets[1], kPacket.data(), kPacket.size()) == 20, "async fixture send failed");
        Expect(static_cast<bool>(channel.SubmitWrite(packets)), "async send submission failed");
        Expect(
            recv(sockets[1], storage.data(), storage.size(), MSG_DONTWAIT) == -1,
            "submission sent a packet before dispatch");
        const auto ready = channel.Dispatch();
        Expect(
            ready.read_ && *ready.read_ && ready.read_->GetValue() == 1 &&
                std::ranges::equal(slots[0].GetPacket(), kPacket) && ready.write_ &&
                ready.write_->packets_written_ == 1 && !ready.write_->error_,
            "async dispatch did not complete both directions");

        Expect(
            static_cast<bool>(channel.SubmitRead(slots)) &&
                static_cast<bool>(channel.SubmitWrite(packets)),
            "async channel could not reuse its slots");
        channel.CancelRead();
        channel.CancelWrite();
        const auto cancelled = channel.Dispatch();
        Expect(
            cancelled.read_ && !*cancelled.read_ &&
                cancelled.read_->GetError() == std::errc::operation_canceled && cancelled.write_ &&
                cancelled.write_->packets_written_ == 0 &&
                cancelled.write_->error_ == std::errc::operation_canceled,
            "async cancellation did not complete exactly the queued operations");
        const auto drained = channel.Dispatch();
        Expect(!drained.read_ && !drained.write_, "async cancellation completed twice");

        Expect(
            static_cast<bool>(
                channel.SubmitRead(slots, Deadline::After(std::chrono::milliseconds(3)))),
            "async timeout submission failed");
        const auto timed = channel.Dispatch(Deadline::After(std::chrono::milliseconds(80)));
        Expect(
            timed.read_ && !*timed.read_ && timed.read_->GetError() == std::errc::timed_out,
            "async read deadline did not expire");

        // A separate process sends to the socket while the parent is in epoll or kqueue.
        const auto deadline = Deadline::After(std::chrono::milliseconds(750));
        Expect(
            static_cast<bool>(channel.SubmitRead(slots, deadline)), "async wait submission failed");
        const auto peer = fork();
        Expect(peer != -1, "async fixture process creation failed");
        if (peer == 0) {
            const timespec delay{0, 20'000'000};
            nanosleep(&delay, nullptr);
            _exit(write(sockets[1], kPacket.data(), kPacket.size()) == 20 ? 0 : 1);
        }
        const auto delivered = channel.Dispatch(deadline);
        int        status    = 0;
        Expect(
            waitpid(peer, &status, 0) == peer && WIFEXITED(status) && WEXITSTATUS(status) == 0,
            "async fixture process failed");
        Expect(
            delivered.read_ && *delivered.read_ && delivered.read_->GetValue() == 1,
            "kernel readiness did not wake asynchronous dispatch");
        const auto stats = channel.GetTrafficStats();
        Expect(
            stats.packets_from_system_ == 2 && stats.bytes_from_system_ == 40 &&
                stats.packets_to_system_ == 1 && stats.bytes_to_system_ == 20,
            "async traffic counters included cancelled or timed out operations");
        Expect(static_cast<bool>(channel.SubmitRead(slots)), "read before teardown failed");
    }
    Expect(fcntl(sockets[0], F_GETFD) == -1, "closing async channel leaked its descriptor");
    static_cast<void>(close(sockets[1]));
}

/**
 * @brief Verify batch boundaries, error isolation and ordering on real private datagram sockets.
 */
void TestDescriptorBatch() {
    std::array<int, 2> sockets{};
    Expect(socketpair(AF_UNIX, SOCK_DGRAM, 0, sockets.data()) == 0, "batch socketpair failed");
    auto reader = VirtualNetwork::AdoptDescriptor(sockets[0]);
    Expect(static_cast<bool>(reader), "batch descriptor adoption failed");

    // One valid packet, a bad IP version, a truncated datagram and another valid packet.
    auto first   = kPacket;
    auto invalid = kPacket;
    invalid[0]   = std::byte{0x75};
    std::array<std::byte, 21> oversized{};
    std::ranges::copy(kPacket, oversized.begin());
    auto last = kPacket;
    last[4]   = std::byte{42};
    Expect(
        write(sockets[1], first.data(), first.size()) == 20 &&
            write(sockets[1], invalid.data(), invalid.size()) == 20 &&
            write(sockets[1], oversized.data(), oversized.size()) == 21 &&
            write(sockets[1], last.data(), last.size()) == 20,
        "unable to inject test datagrams");

    std::array<std::array<std::byte, 20>, 5> buffers;
    std::array<PacketReadSlot, 5>            slots;
    for (std::size_t index = 0; index < slots.size(); ++index) {
        slots[index].buffer_ = buffers[index];
    }
    const auto received = reader.GetValue().ReadPackets(slots);
    Expect(received && received.GetValue() == 4, "datagram batch waited for a full set");
    Expect(
        std::ranges::equal(slots[0].GetPacket(), first) &&
            slots[1].error_ == std::errc::protocol_not_supported && slots[1].GetPacket().empty() &&
            slots[2].error_ == std::errc::message_size && slots[2].GetPacket().empty() &&
            std::ranges::equal(slots[3].GetPacket(), last),
        "batch hid a datagram error or lost a valid packet");
    const auto stats = reader.GetValue().GetTrafficStats();
    Expect(
        stats.packets_from_system_ == 2 && stats.bytes_from_system_ == 40,
        "bad datagrams were counted");

    const std::array<PacketView, 2> outgoing{slots[3].GetPacket(), slots[0].GetPacket()};
    const auto                      sent = reader.GetValue().WritePackets(outgoing);
    Expect(sent.packets_written_ == 2 && !sent.error_, "two-packet socket write failed");
    std::array<std::byte, 21> wire;
    Expect(
        recv(sockets[1], wire.data(), wire.size(), MSG_DONTWAIT) == 20 &&
            std::ranges::equal(std::span(wire).first(20), last) &&
            recv(sockets[1], wire.data(), wire.size(), MSG_DONTWAIT) == 20 &&
            std::ranges::equal(std::span(wire).first(20), first),
        "batch merged datagrams or changed their order");

    // A separate short wait after draining the queue should return a batch-level timeout.
    const auto empty =
        reader.GetValue().ReadPackets(slots, Deadline::After(std::chrono::milliseconds(2)));
    Expect(!empty && empty.GetError() == std::errc::timed_out, "batch wait did not time out");
    static_cast<void>(close(sockets[1]));
}

#if defined(__linux__) && !defined(__ANDROID__) && !defined(__OHOS__)
/**
 * @brief Verify that a full Linux send queue reports exactly the datagrams already sent.
 */
void TestLinuxBatchBackpressure() {
    std::array<int, 2> sockets{};
    Expect(socketpair(AF_UNIX, SOCK_DGRAM, 0, sockets.data()) == 0, "batch queue pair failed");
    const int sendBuffer = 4096;
    Expect(
        setsockopt(sockets[0], SOL_SOCKET, SO_SNDBUF, &sendBuffer, sizeof(sendBuffer)) == 0,
        "could not bound the send queue");
    auto sender = VirtualNetwork::AdoptDescriptor(sockets[0]);
    auto reader = VirtualNetwork::AdoptDescriptor(sockets[1]);
    Expect(sender && reader, "queue endpoint adoption failed");

    // Distinct markers prove that the retries start at the first unsent packet.
    std::array<std::array<std::byte, 20>, kMaximumPacketBatchSize> inputs;
    std::array<std::array<std::byte, 20>, kMaximumPacketBatchSize> outputs;
    std::array<PacketView, inputs.size()>                          packets;
    std::array<PacketReadSlot, outputs.size()>                     slots;
    for (std::size_t index = 0; index < packets.size(); ++index) {
        inputs[index]        = kPacket;
        inputs[index][4]     = static_cast<std::byte>(index);
        packets[index]       = inputs[index];
        slots[index].buffer_ = outputs[index];
    }
    constexpr Deadline noWait(Deadline::TimePoint::min());
    std::size_t        offset = 0;
    while (offset < packets.size()) {
        const auto sent =
            sender.GetValue().WritePackets(std::span(packets).subspan(offset), noWait);
        Expect(sent.packets_written_ != 0 && !sent.error_, "native batch made no send progress");
        if (offset == 0) {
            Expect(sent.packets_written_ < packets.size(), "send queue did not apply backpressure");
        }
        const auto read = reader.GetValue().ReadPackets(slots, noWait);
        Expect(read && read.GetValue() == sent.packets_written_, "kernel sent an unexpected count");
        for (std::size_t index = 0; index < read.GetValue(); ++index) {
            Expect(
                std::ranges::equal(slots[index].GetPacket(), packets[offset + index]),
                "send retry duplicated or skipped a packet");
        }
        offset += sent.packets_written_;
    }
    const auto stats = sender.GetValue().GetTrafficStats();
    Expect(
        stats.packets_to_system_ == packets.size() &&
            stats.bytes_to_system_ == packets.size() * kPacket.size(),
        "batch counters lost a partial native write");
}
#endif

/**
 * @brief Exercise real nonblocking descriptor I/O over a private packet pair.
 */
void TestDescriptor() {
    std::array<int, 2> sockets{};
    Expect(socketpair(AF_UNIX, SOCK_DGRAM, 0, sockets.data()) == 0, "socketpair failed");
    {
        auto adopted = VirtualNetwork::AdoptDescriptor(sockets[0]);
        Expect(static_cast<bool>(adopted), "descriptor adoption failed");
        auto& network = adopted.GetValue();
        Expect(network.GetName() == "tun", "descriptor default name was lost");
        Expect((fcntl(sockets[0], F_GETFD) & FD_CLOEXEC) != 0, "descriptor inherited by children");
        Expect((fcntl(sockets[0], F_GETFL) & O_NONBLOCK) != 0, "descriptor remained blocking");

        std::array<std::byte, 64> buffer{};
        const auto                empty = network.ReadPacketView(buffer);
        Expect(!empty && empty.GetError() == std::errc::timed_out, "empty queue did not time out");

        const auto                deadline = Deadline::After(std::chrono::milliseconds(50));
        std::array<std::byte, 40> ipv6{std::byte{0x60}};
        Expect(write(sockets[1], ipv6.data(), ipv6.size()) == 40, "writing test packet failed");
        const auto read = network.ReadPacket(buffer);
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

#if defined(__linux__) && !defined(__ANDROID__) && !defined(__OHOS__)
    const int character = open("/dev/null", O_RDWR | O_CLOEXEC);
    Expect(character >= 0, "unable to open character device fixture");
    const auto rejected = VirtualNetwork::AdoptDescriptor(character);
    Expect(
        !rejected && rejected.GetError() == std::errc::wrong_protocol_type,
        "adopted a character device without packet boundaries");
    Expect(fcntl(character, F_GETFD) == -1, "rejected character descriptor remained open");
#endif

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
            const auto written = network.WritePacket(kPacket);
            Expect(
                !written && network.GetTrafficStats().packets_to_system_ == 0,
                "closed peer recorded a successful send");
        }
    }
}
#endif

#if defined(_WIN32)
/**
 * @brief Signal a read event from a native system timer.
 * @param context Borrowed event handle.
 */
void CALLBACK SignalRead(PTP_CALLBACK_INSTANCE, void* context, PTP_TIMER) {
    SetEvent(static_cast<HANDLE>(context));
}

/**
 * @brief Verify that a signal arriving during Dispatch wakes the IOCP consumer.
 */
void TestAsyncWindowsEvent() {
    const auto event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    Expect(event != nullptr, "async event creation failed");
    const auto timer = CreateThreadpoolTimer(SignalRead, event, nullptr);
    Expect(timer != nullptr, "async timer creation failed");
    {
        auto device = VirtualNetwork::Adopt(
            std::make_unique<TestDevice>(kPacket, reinterpret_cast<std::intptr_t>(event)));
        Expect(static_cast<bool>(device), "Windows event device adoption failed");
        auto opened = AsyncVirtualNetwork::Adopt(std::move(device).GetValue());
        Expect(static_cast<bool>(opened), "IOCP channel adoption failed");
        std::array<std::byte, 64>     storage{};
        std::array<PacketReadSlot, 1> slots{{{.buffer_ = storage}}};
        auto&                         channel = opened.GetValue();
        Expect(static_cast<bool>(channel.SubmitRead(slots)), "IOCP read submission failed");
        const auto pending = channel.Dispatch(Deadline::After(std::chrono::milliseconds(2)));
        Expect(!pending.read_, "IOCP dispatched an unsignalled event");
        // A relative timeout of 100 ms ensures the notification follows the event-queue wait.
        ULARGE_INTEGER ticks{};
        ticks.QuadPart = static_cast<ULONGLONG>(-1'000'000LL);
        FILETIME due{ticks.LowPart, ticks.HighPart};
        SetThreadpoolTimer(timer, &due, 0, 0);
        const auto ready = channel.Dispatch(Deadline::After(std::chrono::milliseconds(750)));
        Expect(
            ready.read_ && *ready.read_ && ready.read_->GetValue() == 1 &&
                std::ranges::equal(slots[0].GetPacket(), kPacket),
            "IOCP event did not dispatch a packet");
    }
    SetThreadpoolTimer(timer, nullptr, 0, 0);
    WaitForThreadpoolTimerCallbacks(timer, TRUE);
    CloseThreadpoolTimer(timer);
    CloseHandle(event);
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
    TestPacketView();
    TestPacketBatch();
#if defined(XOS_NET_PROXY_TEST_POSIX)
    TestDescriptor();
    TestDescriptorBatch();
#if defined(__APPLE__) || defined(__linux__) || defined(__FreeBSD__) || defined(__NetBSD__) || \
    defined(__OpenBSD__) || defined(__DragonFly__)
    TestAsyncDescriptor();
#endif
#if defined(__linux__) && !defined(__ANDROID__) && !defined(__OHOS__)
    TestLinuxBatchBackpressure();
#endif
#endif
#if defined(_WIN32)
    TestAsyncWindowsEvent();
#endif
    std::cout << "net-proxy tests passed\n";
    return 0;
}
