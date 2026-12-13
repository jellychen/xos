/**
 * @file tcp-segment.cc
 * @brief Bounds-checked TCP header and checksum processing.
 */

#include "net/tcp-segment.h"

#include "abi/syscall.h"
#include "net/ipv4.h"
#include "net/ipv6.h"
#include "net/wire.h"

namespace XOS::MiniOS::Detail {

namespace {

constexpr size_t  kHeader   = 20;
constexpr uint8_t kProtocol = 6;

/**
 * @brief Reads the optional maximum segment size while validating all option bounds.
 * @param data First byte of the options area.
 * @param size Size of the options area.
 * @param mss Result, zero when the option was absent.
 * @return True if the option layout was valid.
 */
bool ReadOptions(const uint8_t* data, size_t size, uint16_t& mss) noexcept {
    for (size_t offset = 0; offset < size;) {
        const uint8_t kind = data[offset++];
        if (kind == 0) {
            break;
        }
        if (kind == 1) {
            continue;
        }
        if (offset == size) {
            return false;
        }

        const uint8_t length = data[offset++];
        if (length < 2 || static_cast<size_t>(length - 2) > size - offset) {
            return false;
        }
        if (kind == 2 && length == 4) {
            mss = ReadBe16(data + offset);
        }
        offset += length - 2;
    }
    return true;
}

}  // namespace

/**
 * @brief Decodes a fully received segment after bounding header, options and payload.
 * @param source IPv4 source address.
 * @param destination IPv4 destination address.
 * @param data TCP wire packet starting at the transport header.
 * @param size Total transport bytes.
 * @param result Parsed header and borrowed payload.
 * @return True when the segment has a valid wire layout and checksum.
 */
bool DecodeTcpSegment(
    uint32_t       source,
    uint32_t       destination,
    const uint8_t* data,
    size_t         size,
    TcpSegment&    result,
    bool           ipv6) noexcept {
    if (size < kHeader || size > kIpv4Payload ||
        FinishChecksum(AccumulateChecksum(
            TransportSum(ipv6, source, destination, size, kProtocol), data, size)) != 0) {
        return false;
    }

    const size_t   header     = (data[12] >> 4) * 4;
    const uint16_t sourcePort = ReadBe16(data);
    const uint16_t targetPort = ReadBe16(data + 2);
    const uint8_t  flags      = data[13];
    if (header < kHeader || header > size || sourcePort == 0 || targetPort == 0 ||
        ((flags & kSyn) != 0 && (flags & (kFin | kRst)) != 0)) {
        return false;
    }
    uint16_t mss = 0;
    if (!ReadOptions(data + kHeader, header - kHeader, mss)) {
        return false;
    }
    result = {
        {     source, sourcePort, ipv6},
        {destination, targetPort, ipv6},
        ReadBe32(data + 4),
        ReadBe32(data + 8),
        ReadBe16(data + 14),
        mss,
        flags,
        data + header,
        size - header
    };
    return true;
}

/**
 * @brief Emits an unscaled TCP segment with an MSS option on SYN.
 * @param segment Host-order header and payload.
 * @return Zero on success or a negated ABI error.
 */
int SendTcpSegment(const TcpSegment& segment) noexcept {
    const bool   syn    = (segment.flags_ & kSyn) != 0;
    const size_t header = kHeader + (syn ? 4 : 0);
    if (segment.length_ > kIpv4Payload - header) {
        return -Abi::kMessageSize;
    }
    uint8_t      bytes[kIpv4Payload]{};
    const size_t length = header + segment.length_;
    WriteBe16(bytes, segment.source_.port_);
    WriteBe16(bytes + 2, segment.destination_.port_);
    WriteBe32(bytes + 4, segment.sequence_);
    WriteBe32(bytes + 8, segment.acknowledgment_);
    bytes[12] = static_cast<uint8_t>(header / 4 << 4);
    bytes[13] = segment.flags_;
    WriteBe16(bytes + 14, segment.window_);
    if (syn) {
        bytes[20] = 2;
        bytes[21] = 4;
        WriteBe16(bytes + 22, segment.source_.ipv6_ ? 1440 : kTcpMss);
    }
    for (size_t index = 0; index < segment.length_; ++index) {
        bytes[header + index] = segment.payload_[index];
    }
    WriteBe16(
        bytes + 16,
        FinishChecksum(AccumulateChecksum(
            TransportSum(
                segment.source_.ipv6_,
                segment.source_.address_,
                segment.destination_.address_,
                length,
                kProtocol),
            bytes,
            length)));
    if (segment.source_.ipv6_) {
        return SendIpv6(segment.destination_.address_, kProtocol, bytes, length);
    }

    return SendIpv4(
        segment.source_.address_, segment.destination_.address_, kProtocol, bytes, length);
}

}  // namespace XOS::MiniOS::Detail
