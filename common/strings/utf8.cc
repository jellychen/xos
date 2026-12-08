/**
 * @file utf8.cc
 * @brief Rejects malformed UTF-8 and supports scalar-oriented operations without copying views.
 */

#include "utf8.h"
#include "ascii.h"
#include "../numerics/checked-math.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <exception>
#include <stdexcept>

namespace XOS::Common {
namespace {

/**
 * @brief Check whether a code point can be represented by UTF-8.
 * @param scalar Candidate Unicode code point.
 * @return True for code points in the Unicode range outside the surrogate block.
 */
bool IsUnicodeScalar(char32_t scalar) noexcept {
    return scalar <= 0x10ffff && (scalar < 0xd800 || scalar > 0xdfff);
}

/**
 * @brief Determine the shortest UTF-8 encoding width after validating the scalar.
 * @param scalar Candidate Unicode code point.
 * @return Width in bytes from one to four.
 * @pre The caller has validated the scalar.
 */
unsigned int Utf8Width(char32_t scalar) noexcept {
    if (scalar < 0x80) {
        return 1;
    }
    return scalar < 0x800 ? 2 : (scalar < 0x10000 ? 3 : 4);
}

/**
 * @brief Append an already validated scalar of known encoded width.
 * @param output Destination string.
 * @param scalar Valid Unicode scalar.
 * @param width Number of encoded bytes, from one to four.
 * @throws std::length_error If the result exceeds string capacity.
 * @throws std::bad_alloc If destination storage cannot grow.
 */
void AppendEncoded(std::string& output, char32_t scalar, unsigned int width) {
    if (width == 1) {
        output.push_back(static_cast<char>(scalar));
        return;
    }

    // Each continuation byte receives the next six bits of the scalar.
    std::array<char, 4> bytes;
    unsigned int        shift  = (width - 1) * 6;
    const unsigned int  prefix = (0xffu << (8 - width)) & 0xffu;
    bytes[0]                   = static_cast<char>(prefix | (scalar >> shift));
    for (unsigned int index = 1; index < width; ++index) {
        shift -= 6;
        bytes[index] = static_cast<char>(0x80u | ((scalar >> shift) & 0x3fu));
    }
    output.append(bytes.data(), width);
}

}  // namespace

/**
 * @brief Read the first scalar and advance only after complete validation.
 * @param text Cursor into borrowed UTF-8 bytes.
 * @return Decoded scalar, with no value for the end of input or invalid encoding.
 */
std::optional<char32_t> ConsumeUtf8(std::string_view& text) noexcept {
    if (text.empty()) {
        return std::nullopt;
    }
    const auto lead = static_cast<unsigned char>(text.front());
    if (lead < 0x80) {
        text.remove_prefix(1);
        return static_cast<char32_t>(lead);
    }
    if (lead < 0xc2 || lead > 0xf4) {
        return std::nullopt;
    }

    // The lead byte determines each sequence's width and its minimum scalar value.
    const std::size_t   count   = lead < 0xe0 ? 2 : (lead < 0xf0 ? 3 : 4);
    const std::uint32_t minimum = count == 2 ? 0x80 : (count == 3 ? 0x800 : 0x10000);
    std::uint32_t       scalar  = lead & (0x7fu >> count);
    if (text.size() < count) {
        return std::nullopt;
    }

    // Append six payload bits from each continuation byte.
    for (std::size_t index = 1; index < count; ++index) {
        const auto byte = static_cast<unsigned char>(text[index]);
        if ((byte & 0xc0) != 0x80) {
            return std::nullopt;
        }
        scalar = (scalar << 6) | (byte & 0x3f);
    }
    if (scalar < minimum || !IsUnicodeScalar(scalar)) {
        return std::nullopt;
    }
    text.remove_prefix(count);
    return static_cast<char32_t>(scalar);
}

/**
 * @brief Verify that the input is comprised entirely of complete scalar encodings.
 * @param text Borrowed UTF-8 bytes.
 * @return True for valid UTF-8, including the empty string.
 */
bool IsValidUtf8(std::string_view text) noexcept {
    constexpr std::uint64_t kHighBits = 0x8080808080808080ULL;
    while (text.size() >= sizeof(kHighBits)) {
        // memcpy permits unaligned input and reads only the bytes within the view.
        std::uint64_t word;
        std::memcpy(&word, text.data(), sizeof(word));
        if ((word & kHighBits) != 0) {
            // Repeated word checks would slow down text with frequent multibyte scalars.
            break;
        }
        text.remove_prefix(sizeof(word));
    }
    while (!text.empty()) {
        if (!ConsumeUtf8(text)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Count complete scalar encodings without allocating.
 * @param text Borrowed UTF-8 bytes.
 * @return Scalar count or an empty optional when validation fails.
 */
std::optional<std::size_t> CountUtf8(std::string_view text) noexcept {
    std::size_t count = 0;
    while (!text.empty()) {
        if (!ConsumeUtf8(text)) {
            return std::nullopt;
        }
        ++count;
    }
    return count;
}

/**
 * @brief Normalize scalar indices and recover their corresponding input byte offsets.
 * @param text Borrowed UTF-8 bytes.
 * @param start Inclusive scalar index.
 * @param end Exclusive scalar index.
 * @return Valid borrowed slice, or no slice when any part of the input is malformed.
 */
std::optional<std::string_view>
SliceUtf8(std::string_view text, std::ptrdiff_t start, std::ptrdiff_t end) noexcept {
    if (IsAscii(text)) {
        // Every ASCII byte is a complete scalar, including embedded NUL.
        return Slice(text, start, end);
    }
    if (start >= 0 && end >= 0) {
        // Forward indices can be resolved while validating. Continue past the slice to
        // reject a malformed suffix without decoding any scalar twice.
        auto           remainder = text;
        std::ptrdiff_t index     = 0;
        const auto     advance   = [&](std::ptrdiff_t limit) noexcept {
            while (index < limit && !remainder.empty()) {
                if (!ConsumeUtf8(remainder)) {
                    return false;
                }
                ++index;
            }
            return true;
        };
        if (!advance(start)) {
            return std::nullopt;
        }
        const auto first = text.size() - remainder.size();
        if (!advance(end) || !IsValidUtf8(remainder)) {
            return std::nullopt;
        }
        return text.substr(first, text.size() - remainder.size() - first);
    }

    const auto count = CountUtf8(text);
    if (!count) {
        return std::nullopt;
    }
    const auto first = Detail::ClampStringIndex(start, *count);
    const auto last  = std::max(first, Detail::ClampStringIndex(end, *count));

    // The first pass validated each scalar, so consuming up to last cannot fail.
    auto remainder = text;
    for (std::size_t index = 0; index < first; ++index) {
        static_cast<void>(ConsumeUtf8(remainder));
    }
    const auto offset = text.size() - remainder.size();
    for (std::size_t index = first; index < last; ++index) {
        static_cast<void>(ConsumeUtf8(remainder));
    }
    return text.substr(offset, text.size() - remainder.size() - offset);
}

/**
 * @brief Validate and append one encoded scalar.
 * @param output Destination string.
 * @param scalar Candidate Unicode code point.
 * @return True on append and false for invalid input.
 * @throws std::length_error If the result exceeds string capacity.
 * @throws std::bad_alloc If destination storage cannot grow.
 */
bool AppendUtf8(std::string& output, char32_t scalar) {
    if (!IsUnicodeScalar(scalar)) {
        return false;
    }
    AppendEncoded(output, scalar, Utf8Width(scalar));
    return true;
}

/**
 * @brief Size and encode a complete scalar sequence with one result allocation.
 * @param scalars Borrowed Unicode code points.
 * @return UTF-8 string or an empty optional when a scalar is invalid.
 * @throws std::length_error If the result exceeds string capacity.
 * @throws std::bad_alloc If output storage cannot be allocated.
 */
std::optional<std::string> EncodeUtf8(std::span<const char32_t> scalars) {
    // Compute the exact result width and validate before allocating.
    std::size_t length = 0;
    for (const auto scalar : scalars) {
        if (!IsUnicodeScalar(scalar)) {
            return std::nullopt;
        }
        const auto updated = CheckedAdd(length, static_cast<std::size_t>(Utf8Width(scalar)));
        if (!updated) {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
            throw std::length_error("UTF-8 output is too large");
#else
            std::terminate();
#endif
        }
        length = *updated;
    }
    std::string output;
    output.reserve(length);
    for (const auto scalar : scalars) {
        AppendEncoded(output, scalar, Utf8Width(scalar));
    }
    return output;
}

/**
 * @brief Validate and decode directly into one pre-sized UTF-32 result.
 * @param text Borrowed UTF-8 bytes.
 * @return UTF-32 string or an empty optional for invalid input.
 * @throws std::length_error If the result exceeds string capacity.
 * @throws std::bad_alloc If output storage cannot be allocated.
 */
std::optional<std::u32string> DecodeUtf8(std::string_view text) {
    const auto count = CountUtf8(text);
    if (!count) {
        return std::nullopt;
    }
    std::u32string decoded;
    decoded.reserve(*count);
    while (!text.empty()) {
        decoded.push_back(*ConsumeUtf8(text));
    }
    return decoded;
}

}  // namespace XOS::Common
