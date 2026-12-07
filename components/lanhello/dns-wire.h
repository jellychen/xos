/**
 * @file dns-wire.h
 * @brief DNS-SD wire format for LanHello's fixed service type.
 */

#ifndef XOS_LANHELLO_DNS_WIRE_H
#define XOS_LANHELLO_DNS_WIRE_H

#include "device.h"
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
 * @brief Read self-contained LanHello DNS-SD announcements and responses.
 * @param packet Complete DNS datagram.
 * @param scope Local zone for IPv6 link-local addresses.
 * @return Devices from matching record sets. A zero port denotes an address withdrawal.
 */
[[nodiscard]] std::vector<Device> ReadAnswer(std::string_view packet, unsigned scope);

}  // namespace XOS::LanHello::Detail

#endif  // XOS_LANHELLO_DNS_WIRE_H
