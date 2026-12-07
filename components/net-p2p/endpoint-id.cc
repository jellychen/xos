/**
 * @file endpoint-id.cc
 * @brief Implements the hexadecimal representation of peer identities.
 */

#include "endpoint-id.h"

namespace XOS::NetP2p {
namespace {

// An explicit alphabet gives the same encoding independently of the locale.
constexpr std::string_view kHex = "0123456789abcdef";

/**
 * @brief Decodes one ASCII hexadecimal digit.
 * @param ch Input character.
 * @return The digit value, or -1 for an invalid character.
 */
int HexValue(char ch) noexcept {
    if (ch >= 'A' && ch <= 'F') {
        return ch - 'A' + 10;
    }
    const auto digit = kHex.find(ch);
    return digit == kHex.npos ? -1 : static_cast<int>(digit);
}

}  // namespace

/**
 * @brief Parses an endpoint identifier from hexadecimal.
 * @param text Text containing the public-key bytes.
 * @return The decoded identifier, or an empty result for malformed text.
 */
std::optional<EndpointId> EndpointId::Parse(std::string_view text) noexcept {
    // Each raw key byte is encoded by exactly two digits.
    EndpointId result;
    if (text.size() != result.bytes_.size() * 2) {
        return std::nullopt;
    }
    for (std::size_t i = 0; i < result.bytes_.size(); ++i) {
        const int high = HexValue(text[2 * i]);
        const int low  = HexValue(text[2 * i + 1]);
        if (high < 0 || low < 0) {
            return std::nullopt;
        }
        result.bytes_[i] = static_cast<std::uint8_t>((high << 4) | low);
    }
    return result;
}

/**
 * @brief Encodes the public key using lowercase hexadecimal digits.
 * @return A 64-character identifier.
 */
std::string EndpointId::ToString() const {
    // Preallocate the complete output so encoding needs only one allocation.
    std::string text(bytes_.size() * 2, '0');
    for (std::size_t i = 0; i < bytes_.size(); ++i) {
        text[2 * i]     = kHex[bytes_[i] >> 4];
        text[2 * i + 1] = kHex[bytes_[i] & 0x0f];
    }
    return text;
}

}  // namespace XOS::NetP2p
