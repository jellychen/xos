/**
 * @file dns-wire.h
 * @brief DNS-SD wire format for LanHello's fixed service type.
 */

#ifndef XOS_LANHELLO_DNS_WIRE_H
#define XOS_LANHELLO_DNS_WIRE_H

#include "device.h"
#include "dns-record.h"
#include "interface.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::LanHello::Detail {

/**
 * @brief Encode a multicast PTR question for the LanHello service.
 * @return DNS wire packet with a zero transaction identifier.
 */
[[nodiscard]] std::string MakeQuery();

/**
 * @brief Encode the PTR, SRV, TXT and address records for one link.
 * @param device Advertisement identity, name and application port.
 * @param link Link whose address will be published.
 * @param goodbye True to send zero TTLs to withdraw the records.
 * @return DNS response suitable for a multicast announcement or reply.
 */
[[nodiscard]] std::string MakeAnswer(const Device& device, const Interface& link, bool goodbye);

/**
 * @brief Check whether a multicast packet asks for a published record.
 * @param packet Complete DNS datagram.
 * @param device Advertisement identity.
 * @return True if a supported question matches.
 */
[[nodiscard]] bool WantsAnswer(std::string_view packet, const Device& device);

/**
 * @brief Decode matching DNS-SD and local address records from one response.
 * @param packet Complete DNS datagram.
 * @param scope Local zone for IPv6 link-local addresses.
 * @return Owned records, including records carried separately from the browse answer.
 */
[[nodiscard]] std::vector<DnsRecord> ReadResponse(std::string_view packet, unsigned scope);

/**
 * @brief Decode the instance label from an escaped LanHello service name.
 * @param name Qualified DNS-SD instance name.
 * @return Case-folded identifier, or an empty string if the instance name is invalid.
 */
[[nodiscard]] std::string ReadInstanceId(std::string_view name);

/**
 * @brief Encode a follow-up query for records absent from the browse response.
 * @param name Previously decoded DNS owner name.
 * @param type Type to query.
 * @return Packet containing one multicast question.
 */
[[nodiscard]] std::string MakeQuery(std::string_view name, DnsType type);

}  // namespace XOS::LanHello::Detail

#endif  // XOS_LANHELLO_DNS_WIRE_H
