/**
 * @file value.cc
 * @brief Converts UUID values between textual, field and integer representations.
 */

#include "uuid.h"
#include "bytes.h"

#include <algorithm>

namespace XOS::Common {
namespace {

/**
 * @brief Decode one ASCII hexadecimal digit.
 * @param unit Character to decode.
 * @return Hex value or -1.
 */
int Digit(char unit) noexcept {
    if (unit >= '0' && unit <= '9') {
        return unit - '0';
    }
    if (unit >= 'a' && unit <= 'f') {
        return unit - 'a' + 10;
    }
    return unit >= 'A' && unit <= 'F' ? unit - 'A' + 10 : -1;
}

}  // namespace

/**
 * @brief Read the 32 relevant hexadecimal digits without allocating a normalized string.
 * @param text Compact, canonical, brace or URN spelling.
 * @param version Optional RFC version override.
 * @return Parsed UUID or a format error.
 */
Result<UUID, std::errc> UUID::Parse(
    std::string_view        text,
    std::optional<unsigned> version) noexcept {
    using Parsed = Result<UUID, std::errc>;
    if (text.starts_with("urn:uuid:")) {
        text.remove_prefix(9);
    } else if (text.starts_with("uuid:")) {
        text.remove_prefix(5);
    }
    if (text.starts_with('{') && text.ends_with('}')) {
        text = text.substr(1, text.size() - 2);
    }
    Bytes       bytes{};
    std::size_t offset = 0;
    for (const auto unit : text) {
        if (unit == '-') {
            continue;
        }
        const auto digit = Digit(unit);
        if (digit < 0 || offset == bytes.size() * 2) {
            return Parsed::Failure(std::errc::invalid_argument);
        }
        bytes[offset / 2] |= static_cast<std::uint8_t>(digit << ((offset & 1U) ? 0 : 4));
        ++offset;
    }
    if (offset != bytes.size() * 2) {
        return Parsed::Failure(std::errc::invalid_argument);
    }
    const UUID uuid(bytes);
    return version ? uuid.WithVersion(*version) : Parsed::Success(uuid);
}

/**
 * @brief Reverse the first three encoded fields of mixed-endian bytes.
 * @param bytes Caller-supplied mixed-endian bytes.
 * @return UUID stored in network order.
 */
UUID UUID::FromBytesLE(const Bytes& bytes) noexcept {
    return UUID(UUID(bytes).GetBytesLE());
}

/**
 * @brief Write the six integer fields in network order.
 * @param fields Borrowed field values.
 * @return Encoded UUID or an oversized node error.
 */
Result<UUID, std::errc> UUID::FromFields(const UuidFields& fields) noexcept {
    using Return = Result<UUID, std::errc>;
    if (fields.node_ >> 48) {
        return Return::Failure(std::errc::invalid_argument);
    }
    Bytes bytes{};
    auto  output = std::span(bytes);
    Detail::WriteUuidField(output.first<4>(), fields.time_low_);
    Detail::WriteUuidField(output.subspan<4, 2>(), fields.time_mid_);
    Detail::WriteUuidField(output.subspan<6, 2>(), fields.time_hi_version_);
    bytes[8] = fields.clock_seq_hi_variant_;
    bytes[9] = fields.clock_seq_low_;
    Detail::WriteUuidField(output.last<6>(), fields.node_);
    return Return::Success(UUID(bytes));
}

/**
 * @brief Convert the two halves of an integer into a UUID value.
 * @param high Most significant 64 bits.
 * @param low Least significant 64 bits.
 * @return Encoded UUID.
 */
UUID UUID::FromInteger(std::uint64_t high, std::uint64_t low) noexcept {
    Bytes bytes{};
    Detail::WriteUuidField(std::span(bytes).first<8>(), high);
    Detail::WriteUuidField(std::span(bytes).last<8>(), low);
    return UUID(bytes);
}

/**
 * @brief Override the RFC variant and named version without changing other bits.
 * @param version Version in the range 1 through 8.
 * @return New UUID or an invalid version error.
 */
Result<UUID, std::errc> UUID::WithVersion(unsigned version) const noexcept {
    using Return = Result<UUID, std::errc>;
    if (version < 1 || version > 8) {
        return Return::Failure(std::errc::invalid_argument);
    }
    auto bytes = bytes_;
    bytes[6]   = static_cast<std::uint8_t>((bytes[6] & 0x0fU) | (version << 4));
    bytes[8]   = static_cast<std::uint8_t>((bytes[8] & 0x3fU) | 0x80U);
    return Return::Success(UUID(bytes));
}

/**
 * @brief Convert the first three integer fields to little-endian bytes.
 * @return Mixed-endian byte representation.
 */
UUID::Bytes UUID::GetBytesLE() const noexcept {
    auto encoded = bytes_;
    std::reverse(encoded.begin(), encoded.begin() + 4);
    std::swap(encoded[4], encoded[5]);
    std::swap(encoded[6], encoded[7]);
    return encoded;
}

/**
 * @brief Read the six logical UUID fields.
 * @return Decoded field values.
 */
UuidFields UUID::GetFields() const noexcept {
    const auto input = std::span(bytes_);
    return {
        static_cast<std::uint32_t>(Detail::ReadUuidField(input.first<4>())),
        static_cast<std::uint16_t>(Detail::ReadUuidField(input.subspan<4, 2>())),
        static_cast<std::uint16_t>(Detail::ReadUuidField(input.subspan<6, 2>())),
        bytes_[8],
        bytes_[9],
        Detail::ReadUuidField(input.last<6>())};
}

/**
 * @brief Read the UUID's 128-bit integer value in two portable halves.
 * @return High and low bits.
 */
std::pair<std::uint64_t, std::uint64_t> UUID::GetInteger() const noexcept {
    const auto input = std::span(bytes_);
    return {Detail::ReadUuidField(input.first<8>()), Detail::ReadUuidField(input.last<8>())};
}

/**
 * @brief Interpret the UUID variant bits in descending prefix specificity.
 * @return Detected variant.
 */
UuidVariant UUID::GetVariant() const noexcept {
    const auto bits = bytes_[8];
    if ((bits & 0x80U) == 0) {
        return UuidVariant::RESERVED_NCS;
    }
    if ((bits & 0xc0U) == 0x80U) {
        return UuidVariant::RFC_9562;
    }
    return (bits & 0xe0U) == 0xc0U ? UuidVariant::RESERVED_MICROSOFT : UuidVariant::RESERVED_FUTURE;
}

/**
 * @brief Read RFC variant version bits.
 * @return Four-bit version value or an empty result.
 */
std::optional<unsigned> UUID::GetVersion() const noexcept {
    return GetVariant() == UuidVariant::RFC_9562 ? std::optional<unsigned>(bytes_[6] >> 4)
                                                 : std::nullopt;
}

/**
 * @brief Reassemble timestamps in the version's documented resolution.
 * @return Gregorian ticks, Unix milliseconds, or an empty result.
 */
std::optional<std::uint64_t> UUID::GetTime() const noexcept {
    switch (GetVersion().value_or(0)) {
    case 1: {
        const auto f = GetFields();
        return (static_cast<std::uint64_t>(f.time_hi_version_ & 0x0fffU) << 48) |
               (static_cast<std::uint64_t>(f.time_mid_) << 32) | f.time_low_;
    }
    case 6:
        return (Detail::ReadUuidField(std::span(bytes_).first<6>()) << 12) |
               (Detail::ReadUuidField(std::span(bytes_).subspan<6, 2>()) & 0x0fffU);
    case 7:  return Detail::ReadUuidField(std::span(bytes_).first<6>());
    default: return std::nullopt;
    }
}

/**
 * @brief Interpret the sequence bits without including the variant.
 * @return Unsigned low 14 bits of the sequence field.
 */
unsigned UUID::GetClockSequence() const noexcept {
    return ((bytes_[8] & 0x3fU) << 8) | bytes_[9];
}

/**
 * @brief Write compact lowercase hex without an intermediate string.
 * @return Owned 32-digit UUID representation.
 */
std::string UUID::AsHex() const {
    constexpr std::string_view kHex = "0123456789abcdef";
    std::string                result(bytes_.size() * 2, '\0');
    for (std::size_t index = 0; index < bytes_.size(); ++index) {
        result[2 * index]     = kHex[bytes_[index] >> 4];
        result[2 * index + 1] = kHex[bytes_[index] & 0xfU];
    }
    return result;
}

/**
 * @brief Format a standard UUID URN into one allocation.
 * @return Complete lowercase URN.
 */
std::string UUID::AsUrn() const {
    constexpr std::string_view kPrefix = "urn:uuid:";
    std::string                value(kPrefix.size() + text_length_, '\0');
    std::copy(kPrefix.begin(), kPrefix.end(), value.begin());
    WriteLowercase(std::span<char, text_length_>(value.data() + kPrefix.size(), text_length_));
    return value;
}

}  // namespace XOS::Common
