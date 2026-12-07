/**
 * @file icmp-decoder.cc
 * @brief Decodes ICMPv4 and ICMPv6 payloads.
 */

#include "icmp-decoder.h"
#include "../capture/packet-wire.h"

#include <algorithm>

namespace Net::Detail {

namespace {

using Bytes = std::span<const std::uint8_t>;

/**
 * @brief Find the ICMPv6 header beyond recognized IPv6 extension headers.
 * @param payload IPv6 payload trimmed to the declared length and captured bytes.
 * @param next Next-header protocol identifier.
 * @return Remaining ICMPv6 bytes, or an empty view if unavailable.
 */
Bytes FindIcmp6(Bytes payload, std::uint8_t next) {
    while (next != 58) {
        if (payload.size() < 8) {
            return {};
        }
        std::size_t headerSize = 0;
        switch (next) {
        case 0:
        case 43:
        case 60: headerSize = (static_cast<std::size_t>(payload[1]) + 1) * 8; break;
        case 44:
            if ((ReadPacketWord(payload, 2) & 0xfff8) != 0) {
                return {};
            }
            headerSize = 8;
            break;
        case 51:
            headerSize = (static_cast<std::size_t>(payload[1]) + 2) * 4;
            if (headerSize < 12) {
                return {};
            }
            break;
        default: return {};
        }
        if (headerSize > payload.size()) {
            return {};
        }
        next    = payload[0];
        payload = payload.subspan(headerSize);
    }
    return payload;
}

}  // namespace

/**
 * @brief Decode an IP packet carrying ICMP, including echo metadata when present.
 * @param bytes Captured bytes starting at the IP header.
 * @param version Version identified by the link layer.
 * @return Decoded ICMP header, or an empty result for other protocols or short headers.
 */
std::optional<IcmpPacket> DecodeIcmp(Bytes bytes, std::uint8_t version) {
    if (bytes.empty() || (bytes[0] >> 4) != version) {
        return std::nullopt;
    }

    IcmpPacket icmp;
    icmp.ip_version_ = version;
    Bytes payload;
    if (version == 4) {
        if (bytes.size() < 20 || bytes[9] != 1 || (ReadPacketWord(bytes, 6) & 0x1fff) != 0) {
            return std::nullopt;
        }
        const auto headerSize = static_cast<std::size_t>(bytes[0] & 0xf) * 4;
        const auto frameSize  = std::min<std::size_t>(bytes.size(), ReadPacketWord(bytes, 2));
        if (headerSize < 20 || headerSize > frameSize) {
            return std::nullopt;
        }
        std::copy_n(bytes.begin() + 12, 4, icmp.source_ip_.begin());
        std::copy_n(bytes.begin() + 16, 4, icmp.destination_ip_.begin());
        payload = bytes.first(frameSize).subspan(headerSize);
    } else {
        if (bytes.size() < 40) {
            return std::nullopt;
        }
        std::copy_n(bytes.begin() + 8, 16, icmp.source_ip_.begin());
        std::copy_n(bytes.begin() + 24, 16, icmp.destination_ip_.begin());
        payload = FindIcmp6(
            bytes.subspan(40, std::min<std::size_t>(bytes.size() - 40, ReadPacketWord(bytes, 4))),
            bytes[6]);
    }

    if (payload.size() < 4) {
        return std::nullopt;
    }
    icmp.type_     = payload[0];
    icmp.code_     = payload[1];
    icmp.checksum_ = ReadPacketWord(payload, 2);
    const bool echo =
        version == 4 ? icmp.type_ == 0 || icmp.type_ == 8 : icmp.type_ == 128 || icmp.type_ == 129;
    if (echo) {
        if (icmp.code_ != 0 || payload.size() < 8) {
            return std::nullopt;
        }
        icmp.identifier_ = ReadPacketWord(payload, 4);
        icmp.sequence_   = ReadPacketWord(payload, 6);
    }
    return icmp;
}

}  // namespace Net::Detail
