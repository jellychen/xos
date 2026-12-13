/**
 * @file tcp.cc
 * @brief Deterministic TCP stream tests with the kernel's wire codec and a controllable link.
 */

#include "abi/poll.h"
#include "abi/syscall.h"
#include "arch/arm64/clock.h"
#include "kernel/frame-allocator.h"
#include "net/ipv4.h"

#include <cstdlib>
#include "net/tcp-segment.h"
#include "net/tcp.h"

#include <array>
#include <cassert>
#include <deque>
#include <string_view>
#include <utility>
#include <vector>

namespace XOS::MiniOS::Detail {

uintptr_t ClaimKernelFrame() noexcept {
    return reinterpret_cast<uintptr_t>(std::aligned_alloc(kPageSize, kPageSize));
}

void ReleaseKernelFrame(uintptr_t frame) noexcept {
    std::free(reinterpret_cast<void*>(frame));
}

namespace {

using namespace Abi;

struct Packet {
    /**
     * @brief Source address supplied to the TCP checksum.
     */
    uint32_t source_;

    /**
     * @brief Destination address supplied to the TCP checksum.
     */
    uint32_t destination_;

    /**
     * @brief Owned TCP segment including its header.
     */
    std::vector<uint8_t> bytes_;
};

std::deque<Packet> g_link;
uint64_t           g_now  = 100;
bool               g_busy = false;

constexpr Endpoint kPeer{kLoopbackIpv4, 8080};
constexpr uint16_t kWindow = 6000;

Packet TakePacket() {
    assert(!g_link.empty());
    Packet packet = std::move(g_link.front());
    g_link.pop_front();
    return packet;
}

TcpSegment Decode(const Packet& packet) {
    TcpSegment segment{};
    assert(DecodeTcpSegment(
        packet.source_, packet.destination_, packet.bytes_.data(), packet.bytes_.size(), segment));
    return segment;
}

class Connection {
public:

    explicit Connection(uint32_t sequence, uint16_t window = kWindow, uint64_t delay = 0)
        : stream_(OpenTcp()), peer_next_(sequence) {
        assert(stream_ != nullptr && g_link.empty());
        assert(ConnectTcp(*stream_, kPeer, true) == -kInProgress);
        const Packet     syn_packet = TakePacket();
        const TcpSegment syn        = Decode(syn_packet);
        assert(syn.flags_ == kSyn);
        local_     = syn.source_;
        send_base_ = syn.sequence_ + 1;
        g_now += delay;
        Deliver(peer_next_ - 1, send_base_, kSyn | kAck, window);
        ExpectAck(peer_next_, 4096);
    }

    void Deliver(
        uint32_t         sequence,
        uint32_t         ack,
        uint8_t          flags,
        uint16_t         window  = kWindow,
        std::string_view payload = {}) const {
        const size_t queued = g_link.size();
        assert(
            SendTcpSegment(
                {kPeer,
                 local_,
                 sequence,
                 ack,
                 window,
                 0,
                 flags,
                 reinterpret_cast<const uint8_t*>(payload.data()),
                 payload.size()}) == 0);
        Packet packet = std::move(g_link.back());
        g_link.pop_back();
        assert(g_link.size() == queued);
        ReceiveTcp(packet.source_, packet.destination_, packet.bytes_.data(), packet.bytes_.size());
    }

    void ExpectAck(uint32_t ack, uint16_t window) const {
        const Packet     packet  = TakePacket();
        const TcpSegment segment = Decode(packet);
        assert(segment.flags_ == kAck && segment.length_ == 0);
        assert(segment.window_ == window && segment.acknowledgment_ == ack);
    }

    void ExpectData(uint32_t seq, const uint8_t* bytes, size_t count) const {
        const Packet     packet  = TakePacket();
        const TcpSegment segment = Decode(packet);
        assert(segment.sequence_ == seq && segment.flags_ == (kAck | kPsh));
        assert(segment.length_ == count);
        for (size_t index = 0; index < count; ++index) {
            assert(segment.payload_[index] == bytes[index]);
        }
    }

    /**
     * @brief Connection owned by the simulated peer fixture.
     */
    TcpStream* stream_;

    /**
     * @brief First peer sequence after the handshake.
     */
    const uint32_t peer_next_;

    /**
     * @brief Ephemeral port learned from the outgoing SYN.
     */
    Endpoint local_{};

    /**
     * @brief First local data sequence after the SYN.
     */
    uint32_t send_base_{};
};

void CheckReassembly() {
    const Connection flow(0xfffffffd);
    const uint32_t   seq = flow.peer_next_;
    const uint32_t   ack = flow.send_base_;

    flow.Deliver(seq + 4, ack, kAck, kWindow, "efgh");
    flow.ExpectAck(seq, 4096);
    flow.Deliver(seq + 6, ack, kAck | kFin, kWindow, "XXij");
    flow.ExpectAck(seq, 4096);
    assert((TcpEvents(*flow.stream_, kPollReadMask) & kPollReadMask) == 0);
    assert(TcpReceiveSize(*flow.stream_, 16) == -kAgain);

    flow.Deliver(seq, ack, kAck, kWindow, "abcdYY");
    flow.ExpectAck(seq + 11, 4086);
    assert((TcpEvents(*flow.stream_, kPollReadMask) & kPollPeerClosed) != 0);
    assert(TcpReceiveSize(*flow.stream_, 16) == 10);
    uint8_t bytes[10];
    PeekTcp(*flow.stream_, bytes, sizeof bytes);
    assert(TcpReceiveSize(*flow.stream_, sizeof bytes) == sizeof bytes);
    ConsumeTcp(*flow.stream_, sizeof bytes);
    flow.ExpectAck(seq + 11, 4096);
    assert(std::string_view(reinterpret_cast<const char*>(bytes), sizeof bytes) == "abcdefghij");
    assert(TcpReceiveSize(*flow.stream_, 16) == 0);
}

void CheckReceiveWindow() {
    const Connection                flow(5000);
    const uint32_t                  seq     = flow.peer_next_;
    const uint32_t                  ack     = flow.send_base_;
    const std::array<char, kTcpMss> payload = [] {
        std::array<char, kTcpMss> bytes{};
        bytes.fill('A');
        return bytes;
    }();
    const std::string_view block(payload.data(), payload.size());
    flow.Deliver(seq + 4094, ack, kAck | kFin, kWindow, "XYZ");
    flow.ExpectAck(seq, 4096);
    flow.Deliver(seq, ack, kAck, kWindow, block);
    flow.ExpectAck(seq + kTcpMss, 4096 - kTcpMss);
    flow.Deliver(seq + 2 * kTcpMss, ack, kAck, kWindow, block);
    flow.ExpectAck(seq + kTcpMss, 4096 - kTcpMss);
    flow.Deliver(seq + kTcpMss, ack, kAck, kWindow, block);
    flow.ExpectAck(seq + 4096, 0);

    uint8_t bytes[4096];
    assert(TcpReceiveSize(*flow.stream_, sizeof bytes) == sizeof bytes);
    PeekTcp(*flow.stream_, bytes, sizeof bytes - 1);
    assert(TcpReceiveSize(*flow.stream_, sizeof bytes - 1) == sizeof bytes - 1);
    ConsumeTcp(*flow.stream_, sizeof bytes - 1);
    flow.ExpectAck(seq + 4096, 4095);
    for (size_t index = 0; index < sizeof bytes - 2; ++index) {
        assert(bytes[index] == 'A');
    }
    assert(bytes[4094] == 'X');

    flow.Deliver(seq + 4095, ack, kAck | kFin, kWindow, "YZ");
    flow.ExpectAck(seq + 4098, 4094);
    assert(TcpReceiveSize(*flow.stream_, sizeof bytes) == 2);
    PeekTcp(*flow.stream_, bytes, 2);
    assert(TcpReceiveSize(*flow.stream_, 2) == 2);
    ConsumeTcp(*flow.stream_, 2);
    flow.ExpectAck(seq + 4098, 4096);
    assert(bytes[0] == 'Y' && bytes[1] == 'Z');
    assert(TcpReceiveSize(*flow.stream_, 1) == 0);
}

void CheckLossRecovery() {
    const Connection          flow(200);
    const uint32_t            seq  = flow.peer_next_;
    const uint32_t            base = flow.send_base_;
    std::array<uint8_t, 8192> payload;
    for (size_t index = 0; index < payload.size(); ++index) {
        payload[index] = static_cast<uint8_t>(index ^ (index >> 8));
    }
    for (size_t offset = 0; offset < payload.size();) {
        const int size = TcpSendSpace(*flow.stream_, payload.size() - offset);
        assert(size > 0);
        WriteTcp(*flow.stream_, payload.data() + offset, size);
        offset += size;
    }
    assert(TcpSendSpace(*flow.stream_, 1) == -kAgain);
    assert((TcpEvents(*flow.stream_, kPollWriteMask) & kPollWriteMask) == 0);
    for (size_t offset = 0; offset < 4 * kTcpMss; offset += kTcpMss) {
        flow.ExpectData(base + offset, payload.data() + offset, kTcpMss);
    }
    flow.ExpectData(base + 4 * kTcpMss, payload.data() + 4 * kTcpMss, kWindow - 4 * kTcpMss);
    assert(g_link.empty());
    for (unsigned duplicate = 1; duplicate <= 3; ++duplicate) {
        flow.Deliver(seq, base, kAck);
        assert(g_link.size() == (duplicate == 3 ? 1u : 0u));
    }
    flow.ExpectData(base, payload.data(), kTcpMss);

    /*
     * The first retransmission fills only the first hole. A partial ACK uncovers a second.
     */
    flow.Deliver(seq, base + 2 * kTcpMss, kAck, kWindow - 2 * kTcpMss);
    flow.ExpectData(base + 2 * kTcpMss, payload.data() + 2 * kTcpMss, kTcpMss);
    assert(g_link.empty());

    /*
     * This leaves bytes outstanding on both sides of the circular queue wrap.
     */
    flow.Deliver(seq, base + kWindow, kAck);
    flow.ExpectData(base + kWindow, payload.data() + kWindow, kTcpMss);
    flow.ExpectData(
        base + kWindow + kTcpMss,
        payload.data() + kWindow + kTcpMss,
        payload.size() - kWindow - kTcpMss);
    assert((TcpEvents(*flow.stream_, kPollWriteMask) & kPollWriteMask) != 0);
    WriteTcp(*flow.stream_, payload.data(), 100);
    flow.ExpectData(base + payload.size(), payload.data(), 100);
    assert(ShutdownTcp(*flow.stream_, 1) == 0 && g_link.empty());

    uint64_t deadline;
    static_cast<void>(PollTcp(deadline));
    g_now = deadline;
    static_cast<void>(PollTcp(deadline));
    flow.ExpectData(base + kWindow, payload.data() + kWindow, kTcpMss);
    assert(g_link.empty() && deadline == g_now + CounterInterval(2));

    flow.Deliver(seq, base + payload.size() + 100, kAck);
    const Packet     fin_packet = TakePacket();
    const TcpSegment fin        = Decode(fin_packet);
    assert(fin.flags_ == (kFin | kAck) && fin.sequence_ == base + payload.size() + 100);
    assert(g_link.empty());
    flow.Deliver(seq, fin.sequence_ + 1, kAck);
}

void CheckPersistAndRetry() {
    const Connection flow(300, 0);
    const uint32_t   seq  = flow.peer_next_;
    const uint32_t   base = flow.send_base_;
    const uint8_t    bytes[]{1, 2, 3};
    assert(TcpSendSpace(*flow.stream_, sizeof bytes) == sizeof bytes);
    WriteTcp(*flow.stream_, bytes, sizeof bytes);
    uint64_t deadline;
    static_cast<void>(PollTcp(deadline));
    assert(g_link.empty() && deadline == g_now + CounterInterval(1));
    g_now = deadline;
    static_cast<void>(PollTcp(deadline));
    flow.ExpectData(base, bytes, 1);
    assert(deadline == g_now + CounterInterval(2));
    flow.Deliver(seq, base, kAck, 0);
    g_now = deadline;
    static_cast<void>(PollTcp(deadline));
    flow.ExpectData(base, bytes, 1);
    assert(deadline == g_now + CounterInterval(4));

    /*
     * The first octet is resent as soon as the window reopens.
     */
    flow.Deliver(seq, base, kAck, 1);
    flow.ExpectData(base, bytes, 1);
    assert(g_link.empty());

    /*
     * A temporarily full NIC queue must leave SND.NXT unchanged and request another attempt.
     */
    assert(SendTcpSegment({kPeer, flow.local_, seq, base + 1, 2, 0, kAck, nullptr, 0}) == 0);
    const Packet update = TakePacket();
    g_busy              = true;
    ReceiveTcp(update.source_, update.destination_, update.bytes_.data(), update.bytes_.size());
    g_busy = false;
    static_cast<void>(PollTcp(deadline));
    assert(g_link.empty() && deadline == g_now + CounterInterval(1));
    g_now = deadline;
    static_cast<void>(PollTcp(deadline));
    flow.ExpectData(base + 1, bytes + 1, 2);
    flow.Deliver(seq, base + 3, kAck);
    static_cast<void>(PollTcp(deadline));
    assert(g_link.empty() && deadline == 0);
}

void CheckAdaptiveTimer() {
    const Connection flow(400, kWindow, 80);
    const uint32_t   seq   = flow.peer_next_;
    const uint32_t   base  = flow.send_base_;
    const uint8_t    value = 42;
    uint64_t         deadline;

    WriteTcp(*flow.stream_, &value, 1);
    flow.ExpectData(base, &value, 1);
    static_cast<void>(PollTcp(deadline));
    assert(deadline == g_now + 240);
    g_now += 80;
    flow.Deliver(seq, base + 1, kAck);

    WriteTcp(*flow.stream_, &value, 1);
    flow.ExpectData(base + 1, &value, 1);
    static_cast<void>(PollTcp(deadline));
    assert(deadline == g_now + 200);
    g_now = deadline;
    static_cast<void>(PollTcp(deadline));
    flow.ExpectData(base + 1, &value, 1);
    assert(deadline == g_now + 400);

    /*
     * The ACK for retransmitted data cannot measure its original round-trip time.
     */
    g_now += 8;
    flow.Deliver(seq, base + 2, kAck);
    WriteTcp(*flow.stream_, &value, 1);
    flow.ExpectData(base + 2, &value, 1);
    static_cast<void>(PollTcp(deadline));
    assert(deadline == g_now + 400);
    g_now += 40;
    flow.Deliver(seq, base + 3, kAck);

    WriteTcp(*flow.stream_, &value, 1);
    flow.ExpectData(base + 3, &value, 1);
    static_cast<void>(PollTcp(deadline));
    assert(deadline == g_now + 203);
    flow.Deliver(seq, base + 4, kAck);
}

}  // namespace

uint64_t CounterNow() noexcept {
    return g_now;
}

uint64_t CounterInterval(unsigned seconds) noexcept {
    return 100 * seconds;
}

int SendIpv6(uint32_t, uint8_t, const uint8_t*, size_t) noexcept {
    std::abort();
}

int SendIpv4(
    uint32_t       source,
    uint32_t       destination,
    uint8_t        protocol,
    const uint8_t* data,
    size_t         size) noexcept {
    assert(protocol == 6);
    if (g_busy) {
        return -Abi::kAgain;
    }
    g_link.push_back({
        source, destination, {data, data + size}
    });
    return 0;
}

}  // namespace XOS::MiniOS::Detail

int main() {
    using namespace XOS::MiniOS::Detail;
    CheckReassembly();
    CheckReceiveWindow();
    CheckLossRecovery();
    CheckPersistAndRetry();
    CheckAdaptiveTimer();
}
