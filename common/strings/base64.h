/**
 * @file base64.h
 * @brief Encodes and decodes canonical standard or URL-safe Base64.
 */

#ifndef COMMON_STRINGS_BASE64_H
#define COMMON_STRINGS_BASE64_H

#include "../types/result.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::Common {

/**
 * @brief Selects a canonical Base64 alphabet and its padding policy.
 */
enum class Base64Alphabet {
    /**
     * @brief Standard alphabet using '+' and '/', with '=' padding.
     */
    STANDARD,

    /**
     * @brief URL-safe alphabet using '-' and '_', without padding.
     */
    URL_SAFE,
};

/**
 * @brief Describes why a bounded Base64 decode failed.
 */
enum class Base64Error {
    /**
     * @brief Noncanonical padding, invalid alphabet character or nonzero trailing bits.
     */
    INVALID_ENCODING,

    /**
     * @brief Expected decoded byte count exceeds the supplied bound or storage capacity.
     */
    OUTPUT_TOO_LARGE,
};

/**
 * @brief Encode bytes in the selected alphabet with its canonical padding.
 * @param bytes Borrowed input payload.
 * @param alphabet Standard padded or URL-safe unpadded encoding.
 * @return Owned ASCII-encoded text.
 * @throws std::length_error If the output would exceed string capacity.
 * @throws std::bad_alloc If output storage cannot be allocated.
 */
[[nodiscard]] std::string EncodeBase64(
    std::span<const std::uint8_t> bytes,
    Base64Alphabet                alphabet = Base64Alphabet::STANDARD);

/**
 * @brief Decode canonical Base64 with an explicit output limit.
 * @param text Borrowed encoded text. ASCII whitespace is rejected.
 * @param maxBytes Maximum number of decoded bytes.
 * @param alphabet Expected alphabet and padding policy.
 * @return Owned payload or a typed error. The output limit is checked before decoding symbols.
 * @throws std::bad_alloc If output storage cannot be allocated.
 */
[[nodiscard]] Result<std::vector<std::uint8_t>, Base64Error> DecodeBase64(
    std::string_view text,
    std::size_t      maxBytes,
    Base64Alphabet   alphabet = Base64Alphabet::STANDARD);

}  // namespace XOS::Common

#endif  // COMMON_STRINGS_BASE64_H
