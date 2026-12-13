/**
 * @file ipv6.cc
 * @brief Single-link Ethernet, IPv6 neighbor discovery and bounded fragment reassembly.
 */

#include "net/ipv6.h"

#include "net/ipv6-neighbor.h"

#include "abi/syscall.h"
#include "arch/arm64/clock.h"
#include "drivers/virtio-net.h"
#include "net/tcp.h"
#include "net/udp.h"

namespace XOS::MiniOS::Detail {

namespace {

constexpr size_t  kPayload       = 1460;
constexpr uint8_t kSolicited[16] = {0xff, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0xff, 0, 0, 2};

constinit Ipv6Neighbor neighbors[16]{};

/**
 * @brief One in-progress datagram and a bitmap of received fragment ranges.
 */
struct Assembly {
    /**
     * @brief Source address suffix identifying the fragment sender.
     */
    uint32_t source_;

    /**
     * @brief Fragment identification shared by this packet.
     */
    uint32_t id_;

    /**
     * @brief Deadline for discarding an incomplete packet.
     */
    uint64_t expires_;

    /**
     * @brief Upper-layer protocol carried by the fragments.
     */
    uint8_t protocol_;

    /**
     * @brief Expected payload length once the final fragment arrives.
     */
    uint16_t total_;

    /**
     * @brief Highest payload boundary seen during reassembly.
     */
    uint16_t high_;

    /**
     * @brief Payload bytes accounted for by received fragments.
     */
    uint16_t received_;

    /**
     * @brief Bitmap tracking occupied fragment ranges.
     */
    uint8_t present_[24];

    /**
     * @brief Reassembly buffer indexed by fragment byte offset.
     */
    uint8_t bytes_[kPayload];
};

constinit Assembly pending[2]{};

bool Equal(const uint8_t* a, const uint8_t* b, size_t length) noexcept {
    for (size_t i = 0; i < length; ++i) {
        if (a[i] != b[i]) {
            return false;
        }
    }
    return true;
}

uint16_t
Checksum(const uint8_t* ip, const uint8_t* bytes, size_t length, uint8_t protocol) noexcept {
    return FinishChecksum(
        AccumulateChecksum(AccumulateChecksum(length + protocol, ip + 8, 32), bytes, length));
}

/**
 * @brief Submit directly into a reserved DMA buffer, including ICMPv6 multicast.
 */
int Submit(
    const uint8_t* mac,
    const uint8_t* target,
    uint8_t        protocol,
    const uint8_t* data,
    size_t         size) noexcept {
    unsigned index;
    auto*    buffer = ReserveEthernet(index);
    if (!buffer) {
        return -Abi::kAgain;
    }

    auto* frame = buffer + 16;
    __builtin_memcpy(frame, mac, 6);
    __builtin_memcpy(frame + 6, GetEthernetAddress(), 6);
    WriteBe16(frame + 12, 0x86dd);
    auto* ip = frame + 14;
    WriteBe32(ip, 0x60000000);
    WriteBe16(ip + 4, size);
    ip[6] = protocol;
    ip[7] = protocol == 58 ? 255 : 64;
    WriteIpv6Address(ip + 8, kIpv6Host);
    __builtin_memcpy(ip + 24, target, 16);
    __builtin_memcpy(ip + 40, data, size);
    if (protocol == 58) {
        WriteBe16(ip + 42, Checksum(ip, ip + 40, size, 58));
    }
    return CommitEthernet(index, 16, 54 + size) ? 0 : -Abi::kAgain;
}

void Solicit(uint32_t host) noexcept {
    uint8_t message[32]{135};
    WriteIpv6Address(message + 8, host);
    message[24] = 1;
    message[25] = 1;
    __builtin_memcpy(message + 26, GetEthernetAddress(), 6);
    uint8_t target[16];
    __builtin_memcpy(target, kSolicited, 16);
    __builtin_memcpy(target + 13, message + 21, 3);
    const uint8_t mac[6] = {0x33, 0x33, 0xff, target[13], target[14], target[15]};
    Submit(mac, target, 58, message, sizeof(message));
}

/**
 * @brief Discard the entire datagram on overlap, inconsistent last length or protocol.
 */
const uint8_t*
Reassemble(uint32_t host, const uint8_t* data, size_t& size, uint8_t& protocol) noexcept {
    if (size <= 8 || data[1] || (data[3] & 6) || (data[0] != 6 && data[0] != 17)) {
        return nullptr;
    }

    const uint32_t id    = ReadBe32(data + 4);
    const unsigned start = ReadBe16(data + 2) & 0xfff8;
    const bool     more  = data[3] & 1;
    protocol             = data[0];
    data += 8;
    size -= 8;
    if (!start && !more) {
        return data;
    }

    const size_t end = start + size;
    if (end > kPayload || (more && size % 8)) {
        return nullptr;
    }

    const auto now  = CounterNow();
    Assembly*  slot = nullptr;
    for (auto& item : pending) {
        if (item.expires_ <= now) {
            slot = &item;
        } else if (item.source_ == host && item.id_ == id) {
            slot = &item;
            break;
        }
    }
    if (!slot) {
        return nullptr;
    }

    auto& part = *slot;
    if (part.expires_ <= now) {
        part           = {};
        part.id_       = id;
        part.source_   = host;
        part.expires_  = now + CounterInterval(60);
        part.protocol_ = protocol;
    }
    if (part.protocol_ != protocol || (!more && (part.total_ || end <= part.high_)) ||
        (part.total_ && end >= part.total_)) {
        part.expires_ = 0;
        return nullptr;
    }
    for (size_t i = start / 8; i < (end + 7) / 8; ++i) {
        auto&         value = part.present_[i / 8];
        const uint8_t mask  = 1u << (i % 8);
        if (value & mask) {
            part.expires_ = 0;
            return nullptr;
        }
        value |= mask;
    }
    if (!more) {
        part.total_ = end;
    }
    if (end > part.high_) {
        part.high_ = end;
    }
    __builtin_memcpy(part.bytes_ + start, data, size);
    part.received_ += size;
    if (part.total_ != part.received_) {
        return nullptr;
    }
    size          = part.total_;
    part.expires_ = 0;
    return part.bytes_;
}
}  // namespace

int SendIpv6(uint32_t host, uint8_t protocol, const uint8_t* data, size_t size) noexcept {
    if (size > kPayload) {
        return -Abi::kMessageSize;
    }
    if (host <= kIpv6Host || !GetEthernetAddress()) {
        return -Abi::kNetworkUnreachable;
    }

    auto& peer = neighbors[host % 16];
    if (peer.host_ != host || peer.expires_ <= CounterNow()) {
        Solicit(host);
        return -Abi::kAgain;
    }
    uint8_t target[16];
    WriteIpv6Address(target, host);
    return Submit(peer.mac_, target, protocol, data, size);
}

int SendUdp6(uint16_t from, Endpoint target, const uint8_t* data, size_t size) noexcept {
    if (size > kPayload - 8) {
        return -Abi::kMessageSize;
    }
    uint8_t bytes[kPayload]{};
    WriteBe16(bytes, from);
    WriteBe16(bytes + 2, target.port_);
    WriteBe16(bytes + 4, size + 8);
    __builtin_memcpy(bytes + 8, data, size);
    const uint16_t checksum = FinishChecksum(AccumulateChecksum(
        TransportSum(true, kIpv6Host, target.address_, size + 8, 17), bytes, size + 8));
    WriteBe16(bytes + 6, checksum ? checksum : 0xffff);
    const int status = SendIpv6(target.address_, 17, bytes, size + 8);
    return status ? status : static_cast<int>(size);
}

bool ReceiveIpv6(const uint8_t* frame, size_t length) noexcept {
    if (length < 54 || (frame[6] & 1)) {
        return false;
    }

    const auto* ip   = frame + 14;
    const auto  host = ReadBe32(ip + 20);
    size_t      size = ReadBe16(ip + 4);
    if ((ip[0] >> 4) != 6 || !ip[7] || size > length - 54 || host <= kIpv6Host ||
        !Ipv6AddressMatches(ip + 8, host)) {
        return false;
    }

    const bool        multicast = Equal(ip + 24, kSolicited, 16);
    constexpr uint8_t group[6]  = {0x33, 0x33, 0xff, 0, 0, 2};
    if (multicast
            ? (!Equal(frame, group, 6) || ip[6] != 58)
            : (!Equal(frame, GetEthernetAddress(), 6) || !Ipv6AddressMatches(ip + 24, kIpv6Host))) {
        return false;
    }
    uint8_t        protocol = ip[6];
    const uint8_t* data     = ip + 40;
    if (protocol == 44) {
        data = Reassemble(host, data, size, protocol);
        if (!data) {
            return false;
        }
    }
    if (Checksum(ip, data, size, protocol)) {
        return false;
    }
    if (protocol == 58) {
        if (ip[7] != 255 || size < 24 || data[1]) {
            return false;
        }
        if (data[0] == 135 && Ipv6AddressMatches(data + 8, kIpv6Host)) {
            uint8_t reply[32]{136, 0, 0, 0, 0x60};
            WriteIpv6Address(reply + 8, kIpv6Host);
            reply[24] = 2;
            reply[25] = 1;
            __builtin_memcpy(reply + 26, GetEthernetAddress(), 6);
            Submit(frame + 6, ip + 8, 58, reply, sizeof(reply));
        } else if (multicast || data[0] != 136 || !Ipv6AddressMatches(data + 8, host)) {
            return false;
        }
    } else if (protocol == 17) {
        if (size < 8 || !ReadBe16(data + 6) || ReadBe16(data + 4) != size) {
            return false;
        }
    } else if (protocol != 6 || size < 20) {
        return false;
    }

    auto& peer    = neighbors[host % 16];
    peer.host_    = host;
    peer.expires_ = CounterNow() + CounterInterval(60);
    __builtin_memcpy(peer.mac_, frame + 6, 6);
    if (protocol == 6) {
        ReceiveTcp(host, kIpv6Host, data, size, true);
    }
    if (protocol != 17) {
        return true;
    }

    return DeliverDatagram(
        {host, ReadBe16(data), true},
        {kIpv6Host, ReadBe16(data + 2), true},
        data + 8,
        size - 8,
        true);
}
}  // namespace XOS::MiniOS::Detail
