/**
 * @file tcp-segment.h
 * @brief Parsed IPv4 TCP headers and wire encoding.
 */

#ifndef MINIOS_NET_TCP_SEGMENT_H
#define MINIOS_NET_TCP_SEGMENT_H

#include "net/endpoint.h"

#include <stddef.h>

namespace XOS::MiniOS::Detail {

/*
 * Wire flags and the maximum send segment on a 1500-byte IPv4 link.
 */
constexpr uint8_t  kFin    = 0x01;
constexpr uint8_t  kSyn    = 0x02;
constexpr uint8_t  kRst    = 0x04;
constexpr uint8_t  kPsh    = 0x08;
constexpr uint8_t  kAck    = 0x10;
constexpr uint16_t kTcpMss = 1460;

/**
 * @brief TCP header with the payload borrowed from its receive packet.
 */
struct TcpSegment {
    /**
     * @brief Local endpoint on transmit, remote endpoint on receive.
     */
    Endpoint source_;

    /**
     * @brief Destination endpoint.
     */
    Endpoint destination_;

    /**
     * @brief First sequence number carried by this segment.
     */
    uint32_t sequence_;

    /**
     * @brief Next sequence number expected by the sender.
     */
    uint32_t acknowledgment_;

    /**
     * @brief Advertised, unscaled receive window.
     */
    uint16_t window_;

    /**
     * @brief SYN MSS or zero for the protocol default.
     */
    uint16_t mss_;

    /**
     * @brief TCP control bits.
     */
    uint8_t flags_;

    /**
     * @brief Payload bytes borrowed for the call.
     */
    const uint8_t* payload_;

    /**
     * @brief Valid payload length, excluding headers.
     */
    size_t length_;
};

/**
 * @brief Validates a received TCP segment and decodes its header.
 * @param source IPv4 source in host byte order.
 * @param destination IPv4 destination in host byte order.
 * @param data Borrowed TCP segment, including its entire header.
 * @param size Number of valid bytes in data.
 * @param result Output retaining borrowed payload bytes on success.
 * @return True for a supported and checksummed segment.
 */
[[nodiscard]] bool DecodeTcpSegment(
    uint32_t       source,
    uint32_t       destination,
    const uint8_t* data,
    size_t         size,
    TcpSegment&    result,
    bool           ipv6 = false) noexcept;

/**
 * @brief Encodes a TCP segment and submits it to IPv4.
 * @param segment Header and borrowed payload.
 * @return Zero on submit or a negative ABI error.
 */
[[nodiscard]] int SendTcpSegment(const TcpSegment& segment) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
