/**
 * @file uuid.h
 * @brief Stores UUIDs in network byte order and converts their canonical text form.
 */

#ifndef COMMON_UUID_UUID_H
#define COMMON_UUID_UUID_H

#include "fields.h"
#include "../types/result.h"

#include <array>
#include <compare>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace XOS::Common {

/**
 * @brief A UUID value stored as 16 bytes in network order, defaulting to the nil UUID.
 */
class UUID final {
public:

    /**
     * @brief Binary UUID layout, with the most significant byte first.
     */
    using Bytes = std::array<std::uint8_t, 16>;

    /**
     * @brief Number of characters in the canonical hyphenated form, excluding a terminator.
     */
    static constexpr std::size_t text_length_ = 36;

    /**
     * @brief Construct the nil UUID.
     */
    constexpr UUID() noexcept = default;

    /**
     * @brief Copy a binary UUID in network order, preserving all version and variant bits.
     * @param bytes Source UUID bytes.
     */
    explicit constexpr UUID(const Bytes& bytes) noexcept : bytes_(bytes) {
    }

    /**
     * @brief Parse compact, canonical, brace-wrapped or URN UUID text.
     * @param text Borrowed ASCII hexadecimal spelling.
     * @param version Optional version override from 1 through 8.
     * @return Parsed UUID or invalid_argument.
     */
    [[nodiscard]] static Result<UUID, std::errc> Parse(
        std::string_view        text,
        std::optional<unsigned> version = {}) noexcept;

    /**
     * @brief Read Microsoft mixed-endian UUID bytes.
     * @param bytes Borrowed byte sequence with the first three fields in little endian.
     * @return UUID in network order.
     */
    [[nodiscard]] static UUID FromBytesLE(const Bytes& bytes) noexcept;

    /**
     * @brief Construct an exact UUID from its six fields.
     * @param fields Borrowed field description.
     * @return UUID or an invalid node-width error.
     */
    [[nodiscard]] static Result<UUID, std::errc> FromFields(const UuidFields& fields) noexcept;

    /**
     * @brief Construct from the two halves of a 128-bit integer.
     * @param high Most significant half.
     * @param low Least significant half.
     * @return UUID in network byte order.
     */
    [[nodiscard]] static UUID FromInteger(std::uint64_t high, std::uint64_t low) noexcept;

    /**
     * @brief Re-encode the UUID with the selected RFC variant and version.
     * @param version Version from 1 through 8.
     * @return Revised value or an invalid version error.
     */
    [[nodiscard]] Result<UUID, std::errc> WithVersion(unsigned version) const noexcept;

    /**
     * @brief Generate an RFC 9562 version 4 UUID using the system random source.
     * @return UUID or the random-source error, including operation_not_supported.
     */
    [[nodiscard]] static Result<UUID, std::error_code> GenerateRandomV4() noexcept;

    /**
     * @brief Encode version 4 and the IETF variant in caller-supplied bytes.
     * @param bytes Source bytes. Use secure random bytes to generate a random UUID.
     * @return Version 4 UUID with the remaining 122 bits unchanged.
     */
    [[nodiscard]] static constexpr UUID FormatRandomDataAsV4(Bytes bytes) noexcept {
        bytes[6] = static_cast<std::uint8_t>((bytes[6] & 0x0fU) | 0x40U);
        bytes[8] = static_cast<std::uint8_t>((bytes[8] & 0x3fU) | 0x80U);
        return UUID(bytes);
    }

    /**
     * @brief Parse the canonical hyphenated format with case-insensitive ASCII hex digits.
     * @param text Borrowed narrow text.
     * @return Parsed UUID or invalid_argument for malformed text.
     */
    [[nodiscard]] static Result<UUID, std::errc> ParseCaseInsensitive(
        std::string_view text) noexcept;

    /**
     * @brief Parse the canonical hyphenated format with case-insensitive ASCII hex digits.
     * @param text Borrowed UTF-16 text.
     * @return Parsed UUID or invalid_argument for malformed text.
     */
    [[nodiscard]] static Result<UUID, std::errc> ParseCaseInsensitive(
        std::u16string_view text) noexcept;

    /**
     * @brief Parse the canonical hyphenated format and require lowercase ASCII hex letters.
     * @param text Borrowed narrow text.
     * @return Parsed UUID or invalid_argument for malformed or uppercase text.
     */
    [[nodiscard]] static Result<UUID, std::errc> ParseLowercase(std::string_view text) noexcept;

    /**
     * @brief Parse the canonical hyphenated format and require lowercase ASCII hex letters.
     * @param text Borrowed UTF-16 text.
     * @return Parsed UUID or invalid_argument for malformed or uppercase text.
     */
    [[nodiscard]] static Result<UUID, std::errc> ParseLowercase(std::u16string_view text) noexcept;

    /**
     * @brief Borrow the UUID in network byte order.
     * @return Bytes valid while this object exists.
     */
    [[nodiscard]] constexpr const Bytes& GetBytes() const& noexcept {
        return bytes_;
    }

    /**
     * @brief Copy the UUID bytes when the value is temporary.
     * @return Owned bytes in network order.
     */
    [[nodiscard]] constexpr Bytes GetBytes() const&& noexcept {
        return bytes_;
    }

    /**
     * @brief Convert to mixed-endian UUID bytes.
     * @return Owned representation with the first three fields reversed.
     */
    [[nodiscard]] Bytes GetBytesLE() const noexcept;

    /**
     * @brief Read all six UUID fields.
     * @return Field values in the Python UUID.fields order.
     */
    [[nodiscard]] UuidFields GetFields() const noexcept;

    /**
     * @brief Read the unsigned integer representation.
     * @return Most significant and least significant 64-bit halves.
     */
    [[nodiscard]] std::pair<std::uint64_t, std::uint64_t> GetInteger() const noexcept;

    /**
     * @brief Decode the variant bits.
     * @return UUID representation variant.
     */
    [[nodiscard]] UuidVariant GetVariant() const noexcept;

    /**
     * @brief Read the four-bit RFC version.
     * @return Version for the RFC variant, or no value for a foreign variant.
     */
    [[nodiscard]] std::optional<unsigned> GetVersion() const noexcept;

    /**
     * @brief Read an embedded version-specific timestamp.
     * @return Gregorian 100-nanosecond ticks for versions 1 and 6, Unix milliseconds for
     *         version 7, or no value for other versions.
     */
    [[nodiscard]] std::optional<std::uint64_t> GetTime() const noexcept;

    /**
     * @brief Read the low 14 sequence bits used by versions 1 and 6.
     * @return Sequence derived from the two clock fields.
     */
    [[nodiscard]] unsigned GetClockSequence() const noexcept;

    /**
     * @brief Read the process-safety status.
     * @return UNKNOWN because the value carries no OS issuance guarantee.
     */
    [[nodiscard]] constexpr SafeUuid GetSafety() const noexcept {
        return SafeUuid::UNKNOWN;
    }

    /**
     * @brief Format the compact hexadecimal representation.
     * @return Owned lowercase 32-character string.
     */
    [[nodiscard]] std::string AsHex() const;

    /**
     * @brief Format the canonical UUID URN.
     * @return Owned string including the urn:uuid: prefix.
     */
    [[nodiscard]] std::string AsUrn() const;

    /**
     * @brief Check for the nil UUID.
     * @return True if all 128 bits are zero.
     */
    [[nodiscard]] constexpr bool IsNil() const noexcept {
        return bytes_ == Bytes{};
    }

    /**
     * @brief Format the UUID using caller-owned storage.
     * @param output Exactly 36 characters to fill, with no trailing NUL.
     */
    void WriteLowercase(std::span<char, text_length_> output) const noexcept;

    /**
     * @brief Format the UUID as owned lowercase hyphenated text.
     * @return Canonical 36-character string.
     * @throws std::bad_alloc If string storage cannot be allocated.
     */
    [[nodiscard]] std::string AsLowercaseString() const;

    /**
     * @brief Compare two UUIDs for exact byte equality.
     * @param other UUID to compare.
     * @return True when all 16 bytes match.
     */
    [[nodiscard]] constexpr bool operator==(const UUID& other) const noexcept = default;

    /**
     * @brief Compare UUIDs lexicographically in network byte order.
     * @param other UUID to compare.
     * @return Strong ordering of the two UUID values.
     */
    [[nodiscard]] constexpr std::strong_ordering operator<=>(const UUID& other) const noexcept {
        for (std::size_t index = 0; index < bytes_.size(); ++index) {
            const auto order = bytes_[index] <=> other.bytes_[index];
            if (order != 0) {
                return order;
            }
        }
        return std::strong_ordering::equal;
    }

private:

    /**
     * @brief UUID bytes in network order.
     */
    Bytes bytes_{};
};

/**
 * @brief All-zero identifier.
 */
inline constexpr UUID kNilUuid{};

/**
 * @brief All-one identifier.
 */
inline constexpr UUID kMaxUuid(UUID::Bytes{
    0xff,
    0xff,
    0xff,
    0xff,
    0xff,
    0xff,
    0xff,
    0xff,
    0xff,
    0xff,
    0xff,
    0xff,
    0xff,
    0xff,
    0xff,
    0xff});

/**
 * @brief DNS name namespace.
 */
inline constexpr UUID kUuidNamespaceDns(UUID::Bytes{
    0x6b,
    0xa7,
    0xb8,
    0x10,
    0x9d,
    0xad,
    0x11,
    0xd1,
    0x80,
    0xb4,
    0x00,
    0xc0,
    0x4f,
    0xd4,
    0x30,
    0xc8});

/**
 * @brief URL namespace.
 */
inline constexpr UUID kUuidNamespaceUrl(UUID::Bytes{
    0x6b,
    0xa7,
    0xb8,
    0x11,
    0x9d,
    0xad,
    0x11,
    0xd1,
    0x80,
    0xb4,
    0x00,
    0xc0,
    0x4f,
    0xd4,
    0x30,
    0xc8});

/**
 * @brief ISO object identifier namespace.
 */
inline constexpr UUID kUuidNamespaceOid(UUID::Bytes{
    0x6b,
    0xa7,
    0xb8,
    0x12,
    0x9d,
    0xad,
    0x11,
    0xd1,
    0x80,
    0xb4,
    0x00,
    0xc0,
    0x4f,
    0xd4,
    0x30,
    0xc8});

/**
 * @brief X.500 directory name namespace.
 */
inline constexpr UUID kUuidNamespaceX500(UUID::Bytes{
    0x6b,
    0xa7,
    0xb8,
    0x14,
    0x9d,
    0xad,
    0x11,
    0xd1,
    0x80,
    0xb4,
    0x00,
    0xc0,
    0x4f,
    0xd4,
    0x30,
    0xc8});

/**
 * @brief Retrieve a stable host node identifier.
 * @return Usable network hardware address or a random multicast node, or an entropy error.
 */
[[nodiscard]] Result<std::uint64_t, std::error_code> GetUuidNode();

/**
 * @brief Generate an RFC 9562 version 1 UUID using Gregorian ticks.
 * @param node Optional low 48 bits of a caller-provided node.
 * @param clockSequence Optional low 14 bits of a clock sequence.
 * @return UUID or a clock or entropy error.
 */
[[nodiscard]] Result<UUID, std::error_code> Uuid1(
    std::optional<std::uint64_t> node          = {},
    std::optional<unsigned>      clockSequence = {});

/**
 * @brief Generate a namespace UUID v3 using the MD5-defined RFC representation.
 * @param nameSpace Borrowed UUID namespace.
 * @param name Borrowed UTF-8 or binary name.
 * @return Named UUID.
 */
[[nodiscard]] UUID Uuid3(const UUID& nameSpace, std::string_view name) noexcept;

/**
 * @brief Generate a version 4 UUID with secure system randomness.
 * @return UUID or the platform entropy error.
 */
[[nodiscard]] inline Result<UUID, std::error_code> Uuid4() noexcept {
    return UUID::GenerateRandomV4();
}

/**
 * @brief Generate a namespace UUID v5 using the SHA-1-defined RFC representation.
 * @param nameSpace Borrowed UUID namespace.
 * @param name Borrowed UTF-8 or binary name.
 * @return Named UUID.
 */
[[nodiscard]] UUID Uuid5(const UUID& nameSpace, std::string_view name) noexcept;

/**
 * @brief Generate a Gregorian time UUID with high-order timestamp fields first.
 * @param node Optional low 48 bits of caller-provided node.
 * @param clockSequence Optional low 14 bits of a caller-provided sequence.
 * @return UUID or a clock or entropy error.
 */
[[nodiscard]] Result<UUID, std::error_code> Uuid6(
    std::optional<std::uint64_t> node          = {},
    std::optional<unsigned>      clockSequence = {});

/**
 * @brief Generate a version 7 Unix-time UUID monotonic within this process.
 * @return UUID or a clock or entropy error.
 */
[[nodiscard]] Result<UUID, std::error_code> Uuid7();

/**
 * @brief Generate a version 8 UUID with caller fields or system random fallback.
 * @param first Optional low 48 bits.
 * @param second Optional low 12 bits.
 * @param third Optional low 62 bits.
 * @return UUID or the entropy error for omitted fields.
 */
[[nodiscard]] Result<UUID, std::error_code> Uuid8(
    std::optional<std::uint64_t> first  = {},
    std::optional<std::uint64_t> second = {},
    std::optional<std::uint64_t> third  = {}) noexcept;

}  // namespace XOS::Common

namespace std {

/**
 * @brief Hashes UUID network bytes for use in unordered containers.
 */
template <>
struct hash<XOS::Common::UUID> {
    /**
     * @brief Hash the value independently of textual representation.
     * @param uuid Borrowed UUID key.
     * @return Hash of the network-order bytes.
     */
    [[nodiscard]] size_t operator()(const XOS::Common::UUID& uuid) const noexcept {
        uint64_t value = 14695981039346656037ULL;
        for (const auto byte : uuid.GetBytes()) {
            value = (value ^ byte) * 1099511628211ULL;
        }
        return static_cast<size_t>(value);
    }
};

}  // namespace std

#endif  // COMMON_UUID_UUID_H
