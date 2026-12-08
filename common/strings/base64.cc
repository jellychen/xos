/**
 * @file base64.cc
 * @brief Implements bounded Base64 decoding and canonical encoding.
 */

#include "base64.h"

#include "escaping.h"

#include <stdexcept>
#include <utility>

namespace XOS::Common {
namespace {

/**
 * @brief Select the exact mapping for the requested alphabet.
 * @param alphabet Padded standard or unpadded URL variant.
 * @return Static string of the 64 symbols in index order.
 */
std::string_view SelectAlphabet(Base64Alphabet alphabet) noexcept {
    return alphabet == Base64Alphabet::STANDARD
               ? "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"
               : "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
}

/**
 * @brief Convert one alphabet byte into six payload bits.
 * @param byte Encoded input symbol.
 * @param alphabet Selected mapping.
 * @return Value 0–63 or -1 for a byte outside the alphabet.
 */
int DecodeSymbol(char byte, std::string_view alphabet) noexcept {
    if (byte >= 'A' && byte <= 'Z') {
        return byte - 'A';
    }
    if (byte >= 'a' && byte <= 'z') {
        return byte - 'a' + 26;
    }
    if (byte >= '0' && byte <= '9') {
        return byte - '0' + 52;
    }
    if (byte == alphabet[62]) {
        return 62;
    }
    return byte == alphabet[63] ? 63 : -1;
}

}  // namespace

/**
 * @brief Group input bits into symbols and append canonical padding if required.
 * @param bytes Borrowed binary payload.
 * @param alphabet Output variant.
 * @return Owned encoded string.
 * @throws std::length_error If the output would exceed string capacity.
 * @throws std::bad_alloc If output storage cannot be allocated.
 */
std::string EncodeBase64(std::span<const std::uint8_t> bytes, Base64Alphabet alphabet) {
    if (bytes.empty()) {
        return {};
    }
    const auto tail     = bytes.size() % 3;
    const auto tailSize = tail == 0 ? 0 : (alphabet == Base64Alphabet::STANDARD ? 4 : tail + 1);
    const auto maxSize  = std::string().max_size();
    if (tailSize > maxSize || bytes.size() / 3 > (maxSize - tailSize) / 4) {
        throw std::length_error("Base64 text exceeds string capacity");
    }
    const std::string_view data(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    return alphabet == Base64Alphabet::STANDARD ? Base64Escape(data) : WebSafeBase64Escape(data);
}

/**
 * @brief Validate padding and tail bits while decoding a bounded binary payload.
 * @param text Borrowed encoded text.
 * @param maxBytes Maximum decoded payload size.
 * @param alphabet Expected input variant.
 * @return Owned decoded bytes or a typed error.
 * @throws std::bad_alloc If output storage cannot be allocated.
 */
Result<std::vector<std::uint8_t>, Base64Error>
DecodeBase64(std::string_view text, std::size_t maxBytes, Base64Alphabet alphabet) {
    using Decoded = Result<std::vector<std::uint8_t>, Base64Error>;
    if (alphabet == Base64Alphabet::STANDARD) {
        // Only one or two trailing padding characters can occur in a four-symbol group.
        if (text.size() % 4 != 0) {
            return Decoded::Failure(Base64Error::INVALID_ENCODING);
        }
        if (text.ends_with("=")) {
            text.remove_suffix(text.ends_with("==") ? 2 : 1);
        }
    }

    // One remaining symbol cannot encode a complete byte. Other residues determine the exact size.
    const auto tail = text.size() % 4;
    if (tail == 1) {
        return Decoded::Failure(Base64Error::INVALID_ENCODING);
    }
    const auto                size = text.size() / 4 * 3 + (tail == 0 ? 0 : tail - 1);
    std::vector<std::uint8_t> output;
    if (size > maxBytes || size > output.max_size()) {
        return Decoded::Failure(Base64Error::OUTPUT_TOO_LARGE);
    }
    output.reserve(size);

    // Reassemble complete bytes, rejecting misplaced padding and symbols from other alphabets.
    const auto    symbols     = SelectAlphabet(alphabet);
    std::uint32_t accumulator = 0;
    unsigned int  bits        = 0;
    for (const auto byte : text) {
        const int value = DecodeSymbol(byte, symbols);
        if (value < 0) {
            return Decoded::Failure(Base64Error::INVALID_ENCODING);
        }
        accumulator = (accumulator << 6) | static_cast<unsigned int>(value);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            output.push_back(static_cast<std::uint8_t>(accumulator >> bits));
        }
    }
    if ((accumulator & ((1u << bits) - 1u)) != 0) {
        return Decoded::Failure(Base64Error::INVALID_ENCODING);
    }
    return Decoded::Success(std::move(output));
}

}  // namespace XOS::Common
