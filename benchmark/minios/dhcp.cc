/**
 * @file dhcp.cc
 * @brief Deterministic lease acquisition, renewal, rebinding and expiry on a fake link.
 */

#include "net/dhcp.h"
#include "net/ipv4-config.h"
#include "net/wire.h"

namespace {

using namespace XOS::MiniOS::Detail;

constexpr uint32_t kAddress = 0xac173215;
constexpr uint32_t kRouter  = 0xac173201;
constexpr uint32_t kBackup  = 0xac173203;
constexpr uint32_t kMask    = 0xffffff80;
constexpr uint8_t  kMac[]   = {0x52, 0x54, 0, 0x12, 0x34, 0x56};

/*
 * One tick per second is enough for the state-machine tests.
 */
uint64_t g_now     = 1;
unsigned g_packets = 0;
uint32_t g_source  = 0;
uint32_t g_target  = 0;
uint32_t g_xid     = 0;
uint8_t  g_kind    = 0;

/**
 * @brief Synthesizes an ordinary DHCP lease response for the current transaction.
 * @param type DHCP message type.
 * @param server Server identifier.
 * @param complete False to end the record in the middle of its option list.
 * @param xid Matching transaction ID unless testing rejection.
 */
void Reply(uint8_t type, uint32_t server, bool complete, uint32_t xid) noexcept {
    uint8_t bytes[300]{};
    bytes[0] = 2;
    bytes[1] = 1;
    bytes[2] = sizeof(kMac);
    WriteBe32(bytes + 4, xid);
    WriteBe32(bytes + 16, kAddress);
    for (unsigned index = 0; index < sizeof(kMac); ++index) {
        bytes[28 + index] = kMac[index];
    }
    WriteBe32(bytes + 236, 0x63825363);
    bytes[240]                  = 53;
    bytes[241]                  = 1;
    bytes[242]                  = type;
    constexpr uint8_t options[] = {54, 1, 3, 6, 51, 58, 59};
    const uint32_t    values[]  = {server, kMask, kRouter, kRouter, 32, 8, 24};
    size_t            offset    = 243;
    for (unsigned index = 0; index < sizeof(options); ++index) {
        bytes[offset++] = options[index];
        bytes[offset++] = 4;
        WriteBe32(bytes + offset, values[index]);
        offset += 4;
    }
    bytes[offset++] = 255;
    ReceiveDhcp(kIpv4Broadcast, bytes, complete ? offset : offset - 2);
}

}  // namespace

namespace XOS::MiniOS::Detail {

/**
 * @brief Returns the fixed address of the test interface.
 */
const uint8_t* GetEthernetAddress() noexcept {
    return kMac;
}

/**
 * @brief Returns a deterministic counter.
 */
uint64_t CounterNow() noexcept {
    return g_now;
}

/**
 * @brief Converts an interval at one tick per second.
 * @param seconds Elapsed seconds.
 * @return Test counter ticks.
 */
uint64_t CounterInterval(unsigned seconds) noexcept {
    return seconds;
}

/**
 * @brief Captures a DHCP transmission instead of sending it to a device.
 * @param source Client IPv4 address.
 * @param destination Selected server or broadcast.
 * @param payload Wire message with DHCP options.
 * @param length Number of valid message bytes.
 * @return Zero when a message has the expected fixed layout.
 */
int SendDhcpPacket(
    uint32_t       source,
    uint32_t       destination,
    const uint8_t* payload,
    size_t         length) noexcept {
    if (length < 243 || payload[240] != 53 || payload[241] != 1) {
        return -1;
    }
    ++g_packets;
    g_source = source;
    g_target = destination;
    g_xid    = ReadBe32(payload + 4);
    g_kind   = payload[242];
    return 0;
}

}  // namespace XOS::MiniOS::Detail

/**
 * @brief Verifies the lease state machine against exact sequence and deadline expectations.
 * @return Nonzero check number on failure.
 */
int main() {
    if (PollDhcp() != 2 || g_packets != 1 || g_kind != 1 || g_source != 0 ||
        g_target != kIpv4Broadcast) {
        return 1;
    }

    const uint32_t discover = g_xid;
    Reply(2, kRouter, false, discover);
    Reply(2, kRouter, true, discover + 1);
    if (PollDhcp() != 2 || g_packets != 1 || GetIpv4Config().address_ != 0) {
        return 2;
    }
    Reply(2, kRouter, true, discover);
    if (PollDhcp() != 2 || g_packets != 2 || g_kind != 3 || g_xid != discover) {
        return 3;
    }
    Reply(5, kBackup, true, discover);
    if (GetIpv4Config().address_ != 0) {
        return 4;
    }
    Reply(5, kRouter, true, discover);
    if (PollDhcp() != 9 || GetIpv4Config().address_ != kAddress || GetIpv4Config().mask_ != kMask ||
        GetIpv4Config().dns_[0] != kRouter) {
        return 5;
    }
    g_now = 9;
    if (PollDhcp() != 10 || g_packets != 3 || g_source != kAddress || g_target != kRouter) {
        return 6;
    }
    g_now = 25;
    if (PollDhcp() != 26 || g_packets != 4 || g_source != kAddress || g_target != kIpv4Broadcast) {
        return 7;
    }
    Reply(5, kBackup, true, g_xid);
    if (PollDhcp() != 33 || GetIpv4Config().address_ != kAddress) {
        return 8;
    }
    g_now = 57;
    if (PollDhcp() != 58 || g_packets != 5 || g_source != 0 || g_target != kIpv4Broadcast ||
        g_kind != 1 || GetIpv4Config().address_ != 0) {
        return 9;
    }
    size_t nameservers;
    static_cast<void>(GetNetworkFile(true, nameservers));
    return nameservers == 0 ? 0 : 10;
}
