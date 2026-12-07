/**
 * @file ipv4.cc
 * @brief Ethernet demultiplexing, ARP, IPv4, ICMP echo and UDP wire processing.
 */

#include "net/ipv4.h"

#include "net/local-packet.h"
#include "net/tcp.h"
#include "net/udp.h"

#include "abi/syscall.h"
#include "drivers/virtio-net.h"
#include "net/wire.h"

namespace XOS::MiniOS::Detail {
namespace {

// QEMU slirp defaults to a /24 with .2 as its gateway.
constexpr uint32_t kGateway      = 0x0a000202;
constexpr uint32_t kNetworkMask  = 0xffffff00;
constexpr unsigned kEthernet     = 14;
constexpr unsigned kIpv4         = 20;
constexpr unsigned kUdpHeader    = 8;
constexpr unsigned kArp          = 28;
constexpr uint16_t kIpv4Type     = 0x0800;
constexpr uint16_t kArpType      = 0x0806;
constexpr uint8_t  kBroadcast[6] = {255, 255, 255, 255, 255, 255};

/**
 * @brief Cached Ethernet neighbor discovered by ARP or an inbound packet.
 */
struct Neighbor {
    /**
     * @brief Routing next hop, or zero for an empty entry.
     */
    uint32_t ip_;
    /**
     * @brief Resolved unicast Ethernet address.
     */
    uint8_t mac_[6];
};

// Small fixed neighbor cache. Socket readability is latched until foreground polling.
constinit Neighbor g_neighbors[8]{};
constinit unsigned g_replace  = 0;
constinit bool     g_datagram = false;

// Defer local delivery until transport state is committed, avoiding reentrant packet handlers.
constexpr unsigned    kLocalQueue = 16;
constinit LocalPacket g_local[kLocalQueue]{};
constinit unsigned    g_local_head  = 0;
constinit unsigned    g_local_count = 0;

/**
 * @brief Copies bytes between non-overlapping packet buffer regions.
 * @param output Writable destination.
 * @param input Readable source.
 * @param length Number of bytes to copy.
 */
void CopyBytes(uint8_t* output, const uint8_t* input, size_t length) noexcept {
    for (size_t index = 0; index < length; ++index) {
        output[index] = input[index];
    }
}

/**
 * @brief Compares Ethernet addresses.
 * @param first First six-byte address.
 * @param second Other six-byte address.
 * @return True when both addresses match.
 */
bool SameMac(const uint8_t* first, const uint8_t* second) noexcept {
    for (unsigned index = 0; index < 6; ++index) {
        if (first[index] != second[index]) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Looks up a known next-hop neighbor.
 * @param ip IPv4 address in host integer order.
 * @return Borrowed neighbor record or null.
 */
Neighbor* FindNeighbor(uint32_t ip) noexcept {
    for (Neighbor& neighbor : g_neighbors) {
        if (neighbor.ip_ == ip && ip != 0) {
            return &neighbor;
        }
    }
    return nullptr;
}

/**
 * @brief Records a unicast IPv4 neighbor.
 * @param ip Resolved next-hop address.
 * @param mac Source MAC from an inbound frame.
 */
void Learn(uint32_t ip, const uint8_t* mac) noexcept {
    if (ip == 0 || (mac[0] & 1) != 0 || ip == kGuestIpv4) {
        return;
    }
    Neighbor* neighbor = FindNeighbor(ip);
    if (neighbor == nullptr) {
        neighbor = &g_neighbors[g_replace++ % (sizeof(g_neighbors) / sizeof(g_neighbors[0]))];
    }
    neighbor->ip_ = ip;
    CopyBytes(neighbor->mac_, mac, sizeof(neighbor->mac_));
}

/**
 * @brief Writes an Ethernet header using the ready interface as source.
 * @param frame Destination header buffer.
 * @param target Destination Ethernet address.
 * @param type Payload EtherType.
 */
void SetFrame(uint8_t* frame, const uint8_t* target, uint16_t type) noexcept {
    CopyBytes(frame, target, 6);
    CopyBytes(frame + 6, GetEthernetAddress(), 6);
    WriteBe16(frame + 12, type);
}

/**
 * @brief Sends an IPv4 ARP request or response.
 * @param operation ARP opcode, 1 to request or 2 to respond.
 * @param targetIp Target protocol address.
 * @param targetMac Resolved Ethernet destination, or null for a broadcast request.
 */
void SendArp(uint16_t operation, uint32_t targetIp, const uint8_t* targetMac) noexcept {
    uint8_t frame[kEthernet + kArp]{};
    SetFrame(frame, targetMac != nullptr ? targetMac : kBroadcast, kArpType);
    uint8_t* arp = frame + kEthernet;
    WriteBe16(arp, 1);
    WriteBe16(arp + 2, kIpv4Type);
    arp[4] = 6;
    arp[5] = 4;
    WriteBe16(arp + 6, operation);
    CopyBytes(arp + 8, GetEthernetAddress(), 6);
    WriteBe32(arp + 14, kGuestIpv4);
    if (targetMac != nullptr) {
        CopyBytes(arp + 18, targetMac, 6);
    }
    WriteBe32(arp + 24, targetIp);
    static_cast<void>(TransmitEthernet(frame, sizeof(frame)));
}

/**
 * @brief Learns a neighbor or answers its query for the configured IPv4 address.
 * @param bytes Readable ARP payload.
 * @param length Available payload length.
 */
void ReceiveArp(const uint8_t* bytes, size_t length) noexcept {
    if (length < kArp || ReadBe16(bytes) != 1 || ReadBe16(bytes + 2) != kIpv4Type ||
        bytes[4] != 6 || bytes[5] != 4 || ReadBe32(bytes + 24) != kGuestIpv4) {
        return;
    }
    const uint16_t operation = ReadBe16(bytes + 6);
    const uint32_t source    = ReadBe32(bytes + 14);
    if (operation == 1 || operation == 2) {
        Learn(source, bytes + 8);
    }
    if (operation == 1) {
        SendArp(2, source, bytes + 8);
    }
}

/**
 * @brief Validates an IPv4 UDP packet and delivers it to a matching socket.
 * @param bytes UDP header and payload.
 * @param length IPv4 payload size.
 * @param source IPv4 source address.
 */
void ReceiveUdp(const uint8_t* bytes, size_t length, uint32_t source) noexcept {
    if (length < kUdpHeader) {
        return;
    }
    const uint16_t wireLength = ReadBe16(bytes + 4);
    if (wireLength < kUdpHeader || wireLength > length || wireLength - kUdpHeader > kUdpPayload) {
        return;
    }
    if (ReadBe16(bytes + 6) != 0 &&
        FinishChecksum(AccumulateChecksum(
            Ipv4PseudoSum(source, kGuestIpv4, wireLength, 17), bytes, wireLength)) != 0) {
        return;
    }
    g_datagram |= DeliverDatagram(
        {source, ReadBe16(bytes)},
        {kGuestIpv4, ReadBe16(bytes + 2)},
        bytes + kUdpHeader,
        wireLength - kUdpHeader);
}

/**
 * @brief Builds a minimal IPv4 header with a valid checksum and DF set.
 * @param ip Writable 20-byte IPv4 header.
 * @param destination IPv4 destination address.
 * @param protocol Protocol number.
 * @param length IPv4 payload bytes.
 */
void SetIpv4(uint8_t* ip, uint32_t destination, uint8_t protocol, size_t length) noexcept {
    ip[0] = 0x45;
    ip[8] = 64;
    ip[9] = protocol;
    WriteBe16(ip + 2, static_cast<uint16_t>(kIpv4 + length));
    WriteBe16(ip + 6, 0x4000);
    WriteBe32(ip + 12, kGuestIpv4);
    WriteBe32(ip + 16, destination);
    WriteBe16(ip + 10, FinishChecksum(AccumulateChecksum(0, ip, kIpv4)));
}

/**
 * @brief Responds to an ICMP echo request without retaining its packet storage.
 * @param bytes Readable ICMP message.
 * @param length ICMP size in bytes.
 * @param source Remotely addressed host.
 * @param mac Ethernet next-hop address for the reply.
 */
void ReceiveIcmp(
    const uint8_t* bytes,
    size_t         length,
    uint32_t       source,
    const uint8_t* mac) noexcept {
    if (length < 8 || length > 1480 || bytes[0] != 8 || bytes[1] != 0 ||
        FinishChecksum(AccumulateChecksum(0, bytes, length)) != 0) {
        return;
    }
    uint8_t frame[kEthernet + kIpv4 + 1480]{};
    SetFrame(frame, mac, kIpv4Type);
    SetIpv4(frame + kEthernet, source, 1, length);
    uint8_t* reply = frame + kEthernet + kIpv4;
    CopyBytes(reply, bytes, length);
    reply[0] = 0;
    WriteBe16(reply + 2, 0);
    WriteBe16(reply + 2, FinishChecksum(AccumulateChecksum(0, reply, length)));
    static_cast<void>(TransmitEthernet(frame, kEthernet + kIpv4 + length));
}

/**
 * @brief Filters destination, EtherType and IPv4 bounds before dispatch.
 * @param frame Borrowed wire frame.
 * @param length Frame length in bytes.
 */
void ReceiveFrame(const uint8_t* frame, size_t length) noexcept {
    if (length < kEthernet ||
        (!SameMac(frame, GetEthernetAddress()) && !SameMac(frame, kBroadcast))) {
        return;
    }
    const uint16_t type = ReadBe16(frame + 12);
    length -= kEthernet;
    const uint8_t* ip = frame + kEthernet;
    if (type == kArpType) {
        ReceiveArp(ip, length);
        return;
    }
    if (type != kIpv4Type || length < kIpv4 || (ip[0] >> 4) != 4 || ip[8] == 0 ||
        (ReadBe16(ip + 6) & 0x3fff) != 0 || ReadBe32(ip + 16) != kGuestIpv4) {
        return;
    }
    const unsigned header = (ip[0] & 0xf) * 4;
    const size_t   packet = ReadBe16(ip + 2);
    if (header < kIpv4 || header > packet || packet > length ||
        FinishChecksum(AccumulateChecksum(0, ip, header)) != 0) {
        return;
    }
    const uint32_t source = ReadBe32(ip + 12);
    Learn((source & kNetworkMask) == (kGuestIpv4 & kNetworkMask) ? source : kGateway, frame + 6);
    if (ip[9] == 17) {
        ReceiveUdp(ip + header, packet - header, source);
    } else if (ip[9] == 1) {
        ReceiveIcmp(ip + header, packet - header, source, frame + 6);
    } else if (ip[9] == 6) {
        ReceiveTcp(source, kGuestIpv4, ip + header, packet - header);
    }
}

/**
 * @brief Processes locally routed packets without calling the input path from a send.
 */
void DrainLocal() noexcept {
    unsigned budget = kLocalQueue * 4;
    while (g_local_count != 0 && budget-- != 0) {
        const LocalPacket packet = g_local[g_local_head];
        g_local_head             = (g_local_head + 1) % kLocalQueue;
        --g_local_count;
        if (packet.protocol_ == 6) {
            ReceiveTcp(packet.source_, packet.destination_, packet.payload_, packet.length_);
        }
    }
    // Enforce an iteration bound even if two endpoints keep generating responses.
    g_local_count = 0;
}

}  // namespace

/**
 * @brief Processes Ethernet input, local transport work and expired network timers.
 * @return Whether a socket reader, writer or connection waiter may proceed.
 */
bool PollNetwork() noexcept {
    ReceiveEthernet(ReceiveFrame);
    DrainLocal();
    bool ready = PollTcp();
    if (g_local_count != 0) {
        DrainLocal();
        ready |= PollTcp();
    }
    ready |= g_datagram;
    g_datagram = false;
    return ready;
}

/**
 * @brief Sends a transport packet using local queuing or the Ethernet next hop.
 * @param source Local host-order IPv4 address.
 * @param destination Destination IPv4 address.
 * @param protocol IPv4 protocol.
 * @param payload Borrowed transport data.
 * @param length Size in bytes excluding the IPv4 header.
 * @return Zero, or a negative ABI error.
 */
int SendIpv4(
    uint32_t       source,
    uint32_t       destination,
    uint8_t        protocol,
    const uint8_t* payload,
    size_t         length) noexcept {
    using namespace Abi;

    if (length > kIpv4Payload) {
        return -kMessageSize;
    }
    if (destination == kGuestIpv4 || destination == kLoopbackIpv4) {
        if (protocol != 6 || source != destination) {
            return -kNetworkUnreachable;
        }
        if (g_local_count == kLocalQueue) {
            return -kAgain;
        }
        LocalPacket& packet = g_local[(g_local_head + g_local_count++) % kLocalQueue];
        packet.source_      = source;
        packet.destination_ = destination;
        packet.protocol_    = protocol;
        packet.length_      = length;
        CopyBytes(packet.payload_, payload, length);
        return 0;
    }
    if (GetEthernetAddress() == nullptr || source != kGuestIpv4) {
        return -kNetworkUnreachable;
    }

    const uint32_t hop =
        (destination & kNetworkMask) == (kGuestIpv4 & kNetworkMask) ? destination : kGateway;
    const Neighbor* neighbor = FindNeighbor(hop);
    if (neighbor == nullptr) {
        SendArp(1, hop, nullptr);
        return -kAgain;
    }

    uint8_t frame[kEthernet + kIpv4 + kIpv4Payload]{};
    SetFrame(frame, neighbor->mac_, kIpv4Type);
    SetIpv4(frame + kEthernet, destination, protocol, length);
    CopyBytes(frame + kEthernet + kIpv4, payload, length);
    return TransmitEthernet(frame, kEthernet + kIpv4 + length) ? 0 : -kAgain;
}

/**
 * @brief Transmits one bounded datagram on the local route or through the resolved Ethernet hop.
 * @param source Caller-bound local endpoint.
 * @param destination Remote IPv4 and port.
 * @param payload Borrowed datagram bytes.
 * @param length Payload length.
 * @return Payload size or a negated ABI error.
 */
int SendDatagram(
    Endpoint       source,
    Endpoint       destination,
    const uint8_t* payload,
    size_t         length) noexcept {
    using namespace Abi;

    if (length > kUdpPayload) {
        return -kMessageSize;
    }
    if (destination.address_ == kLoopbackIpv4 || destination.address_ == kGuestIpv4) {
        if (source.address_ == 0) {
            source.address_ = destination.address_;
        }
        g_datagram |= DeliverDatagram(source, destination, payload, length);
        return static_cast<int>(length);
    }
    if (source.address_ == 0) {
        source.address_ = kGuestIpv4;
    }
    uint8_t udp[kUdpHeader + kUdpPayload]{};
    WriteBe16(udp, source.port_);
    WriteBe16(udp + 2, destination.port_);
    const auto packet = static_cast<uint16_t>(kUdpHeader + length);
    WriteBe16(udp + 4, packet);
    CopyBytes(udp + kUdpHeader, payload, length);
    const uint16_t checksum = FinishChecksum(AccumulateChecksum(
        Ipv4PseudoSum(source.address_, destination.address_, packet, 17), udp, packet));
    WriteBe16(udp + 6, checksum != 0 ? checksum : 0xffff);
    const int status = SendIpv4(source.address_, destination.address_, 17, udp, packet);
    return status == 0 ? static_cast<int>(length) : status;
}

}  // namespace XOS::MiniOS::Detail
