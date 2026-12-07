/**
 * @file bytes.h
 * @brief Packs UUID fields without alignment or host-endian assumptions.
 */

#ifndef COMMON_UUID_BYTES_H
#define COMMON_UUID_BYTES_H

#include <cstdint>
#include <span>

namespace XOS::Common::Detail {

/**
 * @brief Write the low bits of a scalar into a network-order field.
 * @param field Output field of at most eight bytes.
 * @param value Bits to encode.
 */
constexpr void WriteUuidField(std::span<std::uint8_t> field, std::uint64_t value) noexcept {
    for (auto offset = field.size(); offset != 0; --offset) {
        field[offset - 1] = static_cast<std::uint8_t>(value);
        value >>= 8;
    }
}

/**
 * @brief Read a network-order field into a scalar.
 * @param field Input field of at most eight bytes.
 * @return Values interpreted as an unsigned word.
 */
constexpr std::uint64_t ReadUuidField(std::span<const std::uint8_t> field) noexcept {
    std::uint64_t value = 0;
    for (auto unit : field) {
        value = (value << 8) | unit;
    }
    return value;
}

}  // namespace XOS::Common::Detail

#endif  // COMMON_UUID_BYTES_H
