/**
 * @file dhcp.cc
 * @brief DHCPv4 discovery, selected offers, renewal, rebinding and expiry.
 */

#include "net/dhcp.h"

#include "arch/arm64/clock.h"
#include "drivers/virtio-net.h"
#include "net/dhcp-offer.h"
#include "net/udp.h"
#include "net/wire.h"

namespace XOS::MiniOS::Detail {

namespace {

/*
 * DHCP is a BOOTP record followed by the protocol cookie and variable-length options.
 */
constexpr size_t   kHeader   = 240;
constexpr uint32_t kCookie   = 0x63825363;
constexpr uint8_t  kDiscover = 1;
constexpr uint8_t  kOffer    = 2;
constexpr uint8_t  kRequest  = 3;
constexpr uint8_t  kAck      = 5;
constexpr uint8_t  kNak      = 6;

/**
 * @brief Phases of lease acquisition and management for a single Ethernet interface.
 */
enum class State {
    /**
     * @brief Interface has not yet started negotiation.
     */
    IDLE,

    /**
     * @brief Waiting for a server offer.
     */
    SELECTING,

    /**
     * @brief Waiting for the selected server to confirm its offer.
     */
    REQUESTING,

    /**
     * @brief Lease is installed and awaits its renewal time.
     */
    BOUND,

    /**
     * @brief Requesting an extension from the current server.
     */
    RENEWING,

    /**
     * @brief Requesting an extension from any server.
     */
    REBINDING,
};

constinit State     g_state = State::IDLE;
constinit DhcpOffer g_offer{};
constinit uint32_t  g_xid     = 0;
constinit uint64_t  g_next    = 0;
constinit uint64_t  g_rebind  = 0;
constinit uint64_t  g_expires = 0;
constinit unsigned  g_retry   = 0;

/**
 * @brief Starts an exchange with a different transaction ID.
 */
void NewExchange() noexcept {
    g_xid   = (g_xid + 0x9e3779b9u) ^ static_cast<uint32_t>(CounterNow());
    g_retry = 0;
    g_next  = CounterNow();
}

/**
 * @brief Discards a selected or expired lease and returns to discovery.
 */
void Discover() noexcept {
    SetIpv4Config({});
    g_offer   = {};
    g_expires = 0;
    g_rebind  = 0;
    g_state   = State::SELECTING;
    NewExchange();
}

/**
 * @brief Validates a contiguous IPv4 subnet mask.
 * @param mask Host-order mask.
 * @return True for a nonempty contiguous mask.
 */
bool IsNetmask(uint32_t mask) noexcept {
    const uint32_t inverse = ~mask;
    return mask != 0 && (inverse & (inverse + 1)) == 0;
}

/**
 * @brief Checks whether a server-supplied address is usable as a unicast address.
 * @param address Host-order IPv4 address.
 * @return True for a nonempty non-loopback unicast address.
 */
bool IsUnicast(uint32_t address) noexcept {
    const unsigned first = address >> 24;
    return first != 0 && first != 127 && first < 224;
}

/**
 * @brief Rejects the subnet address and directed broadcast on ordinary IPv4 links.
 * @param address Candidate host address.
 * @param mask Valid contiguous subnet mask.
 * @return True when the address can be used on the link.
 */
bool IsHost(uint32_t address, uint32_t mask) noexcept {
    const uint32_t hostMask = ~mask;
    const uint32_t host     = address & hostMask;
    return IsUnicast(address) && (hostMask < 3 || (host != 0 && host != hostMask));
}

/**
 * @brief Parses the options consumed by the DHCP client.
 * @param bytes First option in the message.
 * @param length Available option bytes.
 * @param offer Output message type and lease parameters.
 * @return True when options are bounded and contain an END marker.
 */
bool ParseOptions(const uint8_t* bytes, size_t length, DhcpOffer& offer) noexcept {
    size_t offset = 0;
    while (offset < length) {
        const uint8_t code = bytes[offset++];
        if (code == 255) {
            return offer.type_ != 0;
        }
        if (code == 0) {
            continue;
        }
        if (offset == length) {
            return false;
        }

        const size_t count = bytes[offset++];
        if (count > length - offset) {
            return false;
        }

        const uint8_t* option = bytes + offset;
        if (code == 53 && count == 1 && offer.type_ == 0) {
            offer.type_ = option[0];
        } else if (count >= 4) {
            const uint32_t value = ReadBe32(option);
            switch (code) {
            case 1:
                if (count == 4) {
                    offer.config_.mask_ = value;
                }
                break;
            case 3:
                if (count % 4 == 0) {
                    offer.config_.router_ = value;
                }
                break;
            case 6:
                if (count % 4 == 0) {
                    offer.config_.dns_[0] = value;
                    if (count >= 8) {
                        offer.config_.dns_[1] = ReadBe32(option + 4);
                    }
                }
                break;
            case 51:
                if (count == 4) {
                    offer.lifetime_ = value;
                }
                break;
            case 54:
                if (count == 4) {
                    offer.server_ = value;
                }
                break;
            case 58:
                if (count == 4) {
                    offer.renewal_ = value;
                }
                break;
            case 59:
                if (count == 4) {
                    offer.rebind_ = value;
                }
                break;
            default: break;
            }
        }
        offset += count;
    }
    return false;
}

/**
 * @brief Builds and transmits the message needed in the current exchange.
 */
void Transmit() noexcept {
    uint8_t bytes[300]{};
    bytes[0] = 1;
    bytes[1] = 1;
    bytes[2] = 6;
    WriteBe32(bytes + 4, g_xid);
    const bool     activeLease = g_state == State::RENEWING || g_state == State::REBINDING;
    const uint32_t source      = activeLease ? GetIpv4Config().address_ : 0;
    const uint32_t destination = g_state == State::RENEWING ? g_offer.server_ : kIpv4Broadcast;
    if (destination == kIpv4Broadcast) {
        WriteBe16(bytes + 10, 0x8000);
    }
    WriteBe32(bytes + 12, source);
    const uint8_t* mac = GetEthernetAddress();
    for (unsigned index = 0; index < 6; ++index) {
        bytes[28 + index] = mac[index];
    }
    WriteBe32(bytes + 236, kCookie);

    uint8_t* option = bytes + kHeader;
    *option++       = 53;
    *option++       = 1;
    *option++       = g_state == State::SELECTING ? kDiscover : kRequest;
    if (g_state == State::REQUESTING) {
        *option++ = 50;
        *option++ = 4;
        WriteBe32(option, g_offer.config_.address_);
        option += 4;
        *option++ = 54;
        *option++ = 4;
        WriteBe32(option, g_offer.server_);
        option += 4;
    }
    *option++ = 55;
    *option++ = 5;
    *option++ = 1;
    *option++ = 3;
    *option++ = 6;
    *option++ = 58;
    *option++ = 59;
    *option   = 255;
    static_cast<void>(SendDhcpPacket(source, destination, bytes, sizeof(bytes)));
}

/**
 * @brief Installs a validated lease and schedules its lifecycle milestones.
 * @param offer Valid DHCP acknowledgment with a usable address and subnet.
 */
void Install(DhcpOffer& offer) noexcept {
    if (!IsHost(offer.config_.router_, offer.config_.mask_) ||
        offer.config_.router_ == offer.config_.address_ ||
        ((offer.config_.router_ ^ offer.config_.address_) & offer.config_.mask_) != 0) {
        offer.config_.router_ = 0;
    }
    for (uint32_t& address : offer.config_.dns_) {
        if (!IsUnicast(address)) {
            address = 0;
        }
    }
    SetIpv4Config(offer.config_);
    g_offer   = offer;
    g_state   = State::BOUND;
    g_retry   = 0;
    g_next    = 0;
    g_rebind  = 0;
    g_expires = 0;
    if (offer.lifetime_ != UINT32_MAX) {
        const unsigned lifetime = offer.lifetime_;
        unsigned       renewal  = offer.renewal_;
        unsigned       rebind   = offer.rebind_;
        if (renewal == 0 || renewal >= rebind || rebind >= lifetime) {
            renewal = lifetime / 2;
            rebind  = lifetime - lifetime / 8;
        }
        const uint64_t now = CounterNow();
        g_next             = now + CounterInterval(renewal);
        g_rebind           = now + CounterInterval(rebind);
        g_expires          = now + CounterInterval(lifetime);
    }
}

}  // namespace

/**
 * @brief Drives lease state changes and exponential backoff from the physical counter.
 * @return Earliest pending deadline, including lease boundaries.
 */
uint64_t PollDhcp() noexcept {
    if (GetEthernetAddress() == nullptr) {
        return 0;
    }

    const uint64_t now = CounterNow();
    if (g_state == State::IDLE || (g_expires != 0 && now >= g_expires)) {
        Discover();
    } else if (g_state == State::BOUND && g_next != 0 && now >= g_next) {
        g_state = State::RENEWING;
        NewExchange();
    }
    if (g_state == State::RENEWING && g_rebind != 0 && now >= g_rebind) {
        g_state  = State::REBINDING;
        g_next   = now;
        g_retry  = 0;
        g_rebind = 0;
    }
    if (g_state != State::BOUND && now >= g_next) {
        if (g_retry == 5 && (g_state == State::REQUESTING || g_state == State::SELECTING)) {
            Discover();
        }
        Transmit();
        const unsigned delay = 1u << (g_retry < 5 ? g_retry++ : 5);
        g_next               = now + CounterInterval(delay);
    }
    uint64_t next = g_next;
    if (g_rebind != 0 && (next == 0 || g_rebind < next)) {
        next = g_rebind;
    }
    if (g_expires != 0 && (next == 0 || g_expires < next)) {
        next = g_expires;
    }
    return next;
}

/**
 * @brief Validates a server reply against the active exchange before updating interface state.
 * @param destination IPv4 destination address.
 * @param bytes Complete UDP payload.
 * @param length Valid bytes in the payload.
 */
void ReceiveDhcp(uint32_t destination, const uint8_t* bytes, size_t length) noexcept {
    if (g_state == State::IDLE || g_state == State::BOUND || length < kHeader || bytes[0] != 2 ||
        bytes[1] != 1 || bytes[2] != 6 || ReadBe32(bytes + 4) != g_xid ||
        ReadBe32(bytes + 236) != kCookie) {
        return;
    }

    const uint8_t* mac = GetEthernetAddress();
    for (unsigned index = 0; index < 6; ++index) {
        if (bytes[28 + index] != mac[index]) {
            return;
        }
    }
    DhcpOffer offer{};
    offer.config_.address_ = ReadBe32(bytes + 16);
    const uint32_t current = GetIpv4Config().address_;
    if ((destination != kIpv4Broadcast && destination != current &&
         destination != offer.config_.address_) ||
        !ParseOptions(bytes + kHeader, length - kHeader, offer) || !IsUnicast(offer.server_)) {
        return;
    }

    if (g_state == State::SELECTING) {
        if (offer.type_ == kOffer && IsUnicast(offer.config_.address_)) {
            g_offer = offer;
            g_state = State::REQUESTING;
            g_next  = CounterNow();
            g_retry = 0;
        }
        return;
    }
    if (g_state != State::REBINDING && offer.server_ != g_offer.server_) {
        return;
    }
    if (offer.type_ == kNak) {
        Discover();
        return;
    }
    if (offer.type_ != kAck || offer.lifetime_ == 0) {
        return;
    }
    if (g_state == State::REQUESTING) {
        if (offer.config_.address_ != g_offer.config_.address_) {
            return;
        }
    } else if (offer.config_.address_ == 0) {
        offer.config_.address_ = current;
    }
    if (offer.config_.mask_ == 0) {
        offer.config_.mask_ = g_offer.config_.mask_;
    }
    if (!IsNetmask(offer.config_.mask_) || !IsHost(offer.config_.address_, offer.config_.mask_)) {
        return;
    }
    Install(offer);
}

}  // namespace XOS::MiniOS::Detail
