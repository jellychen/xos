/**
 * @file message.h
 * @brief Internal SSDP datagram parsing and limits.
 */

#ifndef NXR_NET_PROTOCOL_SSDP_MESSAGE_H
#define NXR_NET_PROTOCOL_SSDP_MESSAGE_H

#include "device.h"

#include <cstddef>
#include <optional>
#include <string_view>

namespace Net::Detail {

/**
 * @brief Maximum accepted wire size of one SSDP reply, in bytes.
 */
inline constexpr std::size_t kMaxSsdpReply = 4096;

/**
 * @brief Parse a complete SSDP reply and check that it matches the active search.
 * @param wire Entire borrowed UDP payload.
 * @param target Search target sent to the peer.
 * @return Owned advertisement, or no result if the reply is invalid or unrelated.
 */
[[nodiscard]] std::optional<SsdpDevice> ParseSsdpReply(
    std::string_view wire,
    std::string_view target);

}  // namespace Net::Detail

#endif  // NXR_NET_PROTOCOL_SSDP_MESSAGE_H
