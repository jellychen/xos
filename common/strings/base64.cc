/**
 * @file base64.cc
 * @brief Implements bounded Base64 decoding and canonical encoding.
 */

#include "base64.h"

#include <array>
#include <stdexcept>
#include <utility>

namespace XOS::Common {
namespace {

/**
 * @brief Build a compile-time table mapping alphabet bytes to their six-bit values.
 * @param symbols The 64 symbols in index order.
 * @return Byte-indexed decoding table.
 */
consteval std::array<unsigned char, 256> MakeDecodeTable(std::string_view symbols) noexcept {
    std::array<unsigned char, 256> table;
    table.fill(0xff);
    for (unsigned char digit = 0; digit < symbols.size(); ++digit) {
        table[static_cast<unsigned char>(symbols[digit])] = digit;
    }
    return table;
}

/**
 * @brief Standard and URL-safe Base64 symbol order and matching decoding tables.
 */
constexpr std::string_view kStandard =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
constexpr std::string_view kUrl =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

constexpr auto kStandardDecode = MakeDecodeTable(kStandard);
constexpr auto kUrlDecode      = MakeDecodeTable(kUrl);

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
    const auto maxSize  = std::string{}.max_size();
    if (tailSize > maxSize || bytes.size() / 3 > (maxSize - tailSize) / 4) {
        throw std::length_error("Base64 text exceeds string capacity");
    }
    const auto  symbols  = alphabet == Base64Alphabet::STANDARD ? kStandard : kUrl;
    const auto  complete = bytes.size() - tail;
    std::string output(complete / 3 * 4 + tailSize, '=');
    std::size_t written = 0;
    for (std::size_t index = 0; index < complete; index += 3) {
        const unsigned a  = bytes[index];
        const unsigned b  = bytes[index + 1];
        const unsigned c  = bytes[index + 2];
        output[written++] = symbols[a >> 2];
        output[written++] = symbols[((a & 3U) << 4) | (b >> 4)];
        output[written++] = symbols[((b & 15U) << 2) | (c >> 6)];
        output[written++] = symbols[c & 63U];
    }
    if (tail != 0) {
        const unsigned a  = bytes[complete];
        const unsigned b  = tail == 2 ? bytes[complete + 1] : 0;
        output[written++] = symbols[a >> 2];
        output[written++] = symbols[((a & 3U) << 4) | (b >> 4)];
        if (tail == 2) {
            output[written] = symbols[(b & 15U) << 2];
        }
    }
    return output;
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
    output.resize(size);
    const auto& digits = alphabet == Base64Alphabet::STANDARD ? kStandardDecode : kUrlDecode;
    const auto  digit  = [&](std::size_t index) {
        return digits[static_cast<unsigned char>(text[index])];
    };
    // Four lookups decode three bytes with a single validity check per complete group.
    const auto  complete = text.size() - tail;
    std::size_t written  = 0;
    for (std::size_t index = 0; index < complete; index += 4) {
        const unsigned a = digit(index);
        const unsigned b = digit(index + 1);
        const unsigned c = digit(index + 2);
        const unsigned d = digit(index + 3);
        if ((a | b | c | d) >= 64) {
            return Decoded::Failure(Base64Error::INVALID_ENCODING);
        }
        output[written++] = static_cast<std::uint8_t>((a << 2) | (b >> 4));
        output[written++] = static_cast<std::uint8_t>((b << 4) | (c >> 2));
        output[written++] = static_cast<std::uint8_t>((c << 6) | d);
    }
    if (tail != 0) {
        const unsigned a      = digit(complete);
        const unsigned b      = digit(complete + 1);
        const unsigned c      = tail == 3 ? digit(complete + 2) : 0;
        const bool     unused = tail == 3 ? (c & 3) != 0 : (b & 15) != 0;
        if ((a | b | c) >= 64 || unused) {
            return Decoded::Failure(Base64Error::INVALID_ENCODING);
        }
        output[written++] = static_cast<std::uint8_t>((a << 2) | (b >> 4));
        if (tail == 3) {
            output[written] = static_cast<std::uint8_t>((b << 4) | (c >> 2));
        }
    }
    return Decoded::Success(std::move(output));
}

}  // namespace XOS::Common
