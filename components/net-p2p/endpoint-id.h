/**
 * @file endpoint-id.h
 * @brief Declares the public identity of a peer.
 */

#ifndef XOS_NET_P2P_ENDPOINT_ID_H
#define XOS_NET_P2P_ENDPOINT_ID_H

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace XOS::NetP2p {

/**
 * @brief Identifies an endpoint by its 32-byte Ed25519 public key.
 */
struct EndpointId {
    /**
     * @brief Stores the raw public-key bytes.
     */
    std::array<std::uint8_t, 32> bytes_{};

    /**
     * @brief Parses a 64-character hexadecimal endpoint identifier.
     * @param text Hexadecimal digits, accepted in either case.
     * @return The decoded identifier, or an empty result for malformed text.
     */
    [[nodiscard]] static std::optional<EndpointId> Parse(std::string_view text) noexcept;

    /**
     * @brief Formats the identifier as lowercase hexadecimal.
     * @return A 64-character identifier.
     */
    [[nodiscard]] std::string ToString() const;

    /**
     * @brief Compares two public keys.
     * @param other Identifier to compare with this identifier.
     * @return True when all public-key bytes are equal.
     */
    bool operator==(const EndpointId& other) const noexcept = default;
};

}  // namespace XOS::NetP2p

#endif
