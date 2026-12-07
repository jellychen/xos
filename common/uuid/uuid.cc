/**
 * @file uuid.cc
 * @brief Implements canonical UUID text conversion and secure version 4 generation.
 */

#include "uuid.h"
#include "bytes.h"
#include "../numerics/secure-random.h"

#include <algorithm>

namespace XOS::Common {
namespace {

/**
 * @brief Identify the start of a byte group after the first group.
 * @param index Index into the 16-byte binary UUID.
 * @return True before a hyphen in the canonical text form.
 */
constexpr bool HasSeparatorBefore(std::size_t index) noexcept {
    return index == 4 || index == 6 || index == 8 || index == 10;
}

/**
 * @brief Decode an ASCII hexadecimal digit with an explicit case policy.
 * @param value Narrow or UTF-16 code unit.
 * @param allowUppercase Whether A through F are accepted.
 * @return Digit value, or -1 for invalid input.
 */
constexpr int ReadHex(char32_t value, bool allowUppercase) noexcept {
    if (value >= U'0' && value <= U'9') {
        return static_cast<int>(value - U'0');
    }
    if (value >= U'a' && value <= U'f') {
        return static_cast<int>(value - U'a') + 10;
    }
    if (allowUppercase && value >= U'A' && value <= U'F') {
        return static_cast<int>(value - U'A') + 10;
    }
    return -1;
}

/**
 * @brief Parse groups directly into network-order bytes without a working string.
 * @tparam Char Narrow or UTF-16 code unit type.
 * @param text Borrowed UUID text.
 * @param allowUppercase Whether uppercase hex digits are accepted.
 * @return Parsed UUID or invalid_argument.
 */
template <class Char>
Result<UUID, std::errc> ParseUuid(std::basic_string_view<Char> text, bool allowUppercase) noexcept {
    using Parsed = Result<UUID, std::errc>;
    if (text.size() != UUID::text_length_) {
        return Parsed::Failure(std::errc::invalid_argument);
    }
    UUID::Bytes bytes;
    std::size_t offset = 0;
    for (std::size_t index = 0; index < bytes.size(); ++index) {
        if (HasSeparatorBefore(index) && text[offset++] != '-') {
            return Parsed::Failure(std::errc::invalid_argument);
        }
        const auto high = ReadHex(static_cast<char32_t>(text[offset++]), allowUppercase);
        const auto low  = ReadHex(static_cast<char32_t>(text[offset++]), allowUppercase);
        if (high < 0 || low < 0) {
            return Parsed::Failure(std::errc::invalid_argument);
        }
        bytes[index] = static_cast<std::uint8_t>((high << 4) | low);
    }
    return Parsed::Success(UUID(bytes));
}

}  // namespace

/**
 * @brief Fill a UUID-sized buffer from the system source before setting the version and variant.
 * @return Version 4 UUID or the native random-source failure.
 */
Result<UUID, std::error_code> UUID::GenerateRandomV4() noexcept {
    using Generated = Result<UUID, std::error_code>;
    Bytes      bytes;
    const auto error = FillRandomBytes(std::as_writable_bytes(std::span(bytes)));
    return error ? Generated::Failure(error) : Generated::Success(FormatRandomDataAsV4(bytes));
}

/**
 * @brief Parse narrow canonical UUID text, accepting either case of ASCII hex digits.
 * @param text Borrowed UUID spelling.
 * @return UUID or invalid_argument.
 */
Result<UUID, std::errc> UUID::ParseCaseInsensitive(std::string_view text) noexcept {
    return ParseUuid(text, true);
}

/**
 * @brief Parse UTF-16 canonical UUID text, accepting either case of ASCII hex digits.
 * @param text Borrowed UUID spelling.
 * @return UUID or invalid_argument.
 */
Result<UUID, std::errc> UUID::ParseCaseInsensitive(std::u16string_view text) noexcept {
    return ParseUuid(text, true);
}

/**
 * @brief Parse narrow canonical UUID text with lowercase hexadecimal letters.
 * @param text Borrowed UUID spelling.
 * @return UUID or invalid_argument.
 */
Result<UUID, std::errc> UUID::ParseLowercase(std::string_view text) noexcept {
    return ParseUuid(text, false);
}

/**
 * @brief Parse UTF-16 canonical UUID text with lowercase hexadecimal letters.
 * @param text Borrowed UUID spelling.
 * @return UUID or invalid_argument.
 */
Result<UUID, std::errc> UUID::ParseLowercase(std::u16string_view text) noexcept {
    return ParseUuid(text, false);
}

/**
 * @brief Emit hyphen-separated lowercase hex digits directly into the output.
 * @param output Span for the complete canonical form without a terminating NUL.
 */
void UUID::WriteLowercase(std::span<char, text_length_> output) const noexcept {
    constexpr std::string_view kHex   = "0123456789abcdef";
    std::size_t                offset = 0;
    for (std::size_t index = 0; index < bytes_.size(); ++index) {
        if (HasSeparatorBefore(index)) {
            output[offset++] = '-';
        }
        const auto byte  = bytes_[index];
        output[offset++] = kHex[byte >> 4];
        output[offset++] = kHex[byte & 0x0fU];
    }
}

/**
 * @brief Allocate the exact display length and write canonical UUID text.
 * @return Owned lowercase string.
 * @throws std::bad_alloc If string storage cannot be allocated.
 */
std::string UUID::AsLowercaseString() const {
    std::string text(text_length_, '\0');
    WriteLowercase(std::span<char, text_length_>(text.data(), text_length_));
    return text;
}

}  // namespace XOS::Common
