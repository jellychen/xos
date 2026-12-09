/**
 * @file id.h
 * @brief Provides compile-time UUID literals for component declarations.
 */

#ifndef XOS_XCOM_ID_H
#define XOS_XCOM_ID_H

#include "interface-id.h"

#include <array>
#include <cstdlib>
#include <optional>
#include <string_view>

namespace XOS::Xcom {

/**
 * @brief UUID representation used by the native ABI.
 */
using Id = XcomId;

namespace Detail {

/**
 * @brief Decode one hexadecimal digit without locale-dependent conversion.
 * @param digit ASCII character to decode.
 * @return Numeric value of the digit, or 16 when invalid.
 */
constexpr uint8_t DecodeHex(char digit) noexcept {
    if (digit >= '0' && digit <= '9') {
        return static_cast<uint8_t>(digit - '0');
    }
    if (digit >= 'a' && digit <= 'f') {
        return static_cast<uint8_t>(digit - 'a' + 10);
    }
    if (digit >= 'A' && digit <= 'F') {
        return static_cast<uint8_t>(digit - 'A' + 10);
    }
    return 16;
}

}  // namespace Detail

/**
 * @brief Parse a canonical UUID without allocation or locale-dependent conversion.
 * @param text UUID written as 8-4-4-4-12 case-insensitive hexadecimal digits.
 * @return Parsed UUID or an empty optional when the text is malformed.
 */
[[nodiscard]] constexpr std::optional<Id> ParseId(std::string_view text) noexcept {
    if (text.size() != 36 || text[8] != '-' || text[13] != '-' || text[18] != '-' ||
        text[23] != '-') {
        return std::nullopt;
    }

    // The four separators are skipped without changing UUID byte order.
    Id          result{};
    std::size_t textIndex = 0;
    for (auto& byte : result.bytes_) {
        if (textIndex == 8 || textIndex == 13 || textIndex == 18 || textIndex == 23) {
            ++textIndex;
        }
        const auto high = Detail::DecodeHex(text[textIndex]);
        const auto low  = Detail::DecodeHex(text[textIndex + 1]);
        if (high == 16 || low == 16) {
            return std::nullopt;
        }
        byte = static_cast<uint8_t>((high << 4) | low);
        textIndex += 2;
    }
    return result;
}

/**
 * @brief Declare an interface, class or module UUID at compile time.
 * @param literal UUID written in canonical hyphenated form.
 * @return UUID with the same byte order as the literal.
 * @pre The literal is well-formed. Invalid literals fail constant evaluation.
 */
[[nodiscard]] consteval Id MakeId(std::string_view literal) {
    const auto id = ParseId(literal);
    if (!id) {
        std::abort();
    }
    return *id;
}

/**
 * @brief Get the UUID of a C++ interface declaration.
 * @tparam Interface Generated or handwritten interface tag.
 * @return The stable IID.
 */
template <class Interface>
[[nodiscard]] constexpr const Id& GetIid() noexcept {
    return Interface::id_;
}

/**
 * @brief Get the declared UUID of a component class.
 * @tparam Object Component declaring a static cid_.
 * @return The stable CID.
 */
template <class Object>
[[nodiscard]] constexpr const Id& GetCid() noexcept {
    return Object::cid_;
}

/**
 * @brief Format a native UUID without allocating storage.
 * @param id UUID to format.
 * @return Canonical lower-case UUID followed by a NUL terminator.
 */
[[nodiscard]] constexpr std::array<char, 37> FormatId(const Id& id) noexcept {
    constexpr std::string_view kDigits = "0123456789abcdef";
    std::array<char, 37>       text{};
    std::size_t                offset = 0;
    for (const auto byte : id.bytes_) {
        if (offset == 8 || offset == 13 || offset == 18 || offset == 23) {
            text[offset++] = '-';
        }
        text[offset++] = kDigits[byte >> 4];
        text[offset++] = kDigits[byte & 0x0f];
    }
    return text;
}

}  // namespace XOS::Xcom

#endif  // XOS_XCOM_ID_H
