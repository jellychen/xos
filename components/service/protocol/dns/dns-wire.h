/**
 * @file dns-wire.h
 * @brief Declares DNS packet processing shared by the UDP and TCP server paths.
 */

#ifndef XOS_SERVICE_DNS_WIRE_H
#define XOS_SERVICE_DNS_WIRE_H

#include "../../service.h"

namespace XOS::Service::Detail {

/**
 * @brief Decode one DNS query and build a size-limited response.
 * @param input One complete DNS packet without a TCP length prefix.
 * @param stream True when the response is carried over TCP.
 * @param handler Borrowed application callback for valid standard questions.
 * @return Owned response, or an empty string for a packet that should be dropped.
 */
[[nodiscard]] std::string
AnswerDns(std::string_view input, bool stream, const EventLoop::DnsHandler& handler);

/**
 * @brief Read a big-endian DNS 16-bit field.
 * @param bytes Packet or stream bytes.
 * @param offset Offset with at least two readable bytes.
 * @return Numeric field value.
 */
[[nodiscard]] std::uint16_t ReadDns16(std::string_view bytes, std::size_t offset) noexcept;

/**
 * @brief Append a big-endian DNS 16-bit field.
 * @param bytes Destination packet or stream bytes.
 * @param value Field value.
 */
void AppendDns16(std::string& bytes, std::uint16_t value);

}  // namespace XOS::Service::Detail

#endif  // XOS_SERVICE_DNS_WIRE_H
