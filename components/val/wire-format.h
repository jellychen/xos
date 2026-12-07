/**
 * @file wire-format.h
 * @brief Defines private constants and byte operations for Val wire version one.
 */

#ifndef COMPONENTS_VAL_WIRE_FORMAT_H
#define COMPONENTS_VAL_WIRE_FORMAT_H

#include "codec.h"

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace XOS::Val::Detail {

/** @brief Store an operation's status when the caller asked for it. */
inline void SetCodecError(CodecError* output, CodecError status) noexcept {
    if (output) {
        *output = status;
    }
}

/** @brief Magic bytes and binary format version. */
inline constexpr std::array<std::uint8_t, 4> kWireHeader{0x56, 0x41, 0x4c, 1};
/** @brief Maximum number of nesting edges below the root. */
inline constexpr std::size_t kWireDepth = 128;
/** @brief Read-only bit shared by all tags. */
inline constexpr std::uint8_t kWireReadOnly = 0x80;

/** @brief Stable tags in wire version one. */
enum class WireTag : std::uint8_t {
    /** @brief Null without a payload. */
    NULL_VALUE = 0,
    /** @brief Boolean false without a payload. */
    FALSE_VALUE = 1,
    /** @brief Boolean true without a payload. */
    TRUE_VALUE = 2,
    /** @brief Eight bytes of signed integer data. */
    INT64 = 3,
    /** @brief Eight bytes of unsigned integer data. */
    UINT64 = 4,
    /** @brief Eight bytes of IEEE 754 double precision data. */
    DOUBLE = 5,
    /** @brief Length and uninterpreted text bytes. */
    STRING = 6,
    /** @brief Length and raw binary bytes. */
    BUFFER = 7,
    /** @brief Element count followed by tagged elements. */
    ARRAY = 8,
    /** @brief Member count followed by length-prefixed keys and tagged values. */
    OBJECT = 9,
};

/**
 * @brief Write a word using little-endian byte order without alignment requirements.
 * @param output Storage for eight bytes.
 * @param word Host integer value.
 */
inline void StoreWord(std::uint8_t* output, std::uint64_t word) noexcept {
    if constexpr (std::endian::native == std::endian::little) {
        std::memcpy(output, &word, sizeof(word));
    } else {
        for (std::size_t index = 0; index < sizeof(word); ++index) {
            output[index] = static_cast<std::uint8_t>(word >> (index * 8));
        }
    }
}

/**
 * @brief Load an unaligned little-endian word.
 * @param input Storage containing eight bytes.
 * @return Host integer value.
 */
[[nodiscard]] inline std::uint64_t LoadWord(const std::uint8_t* input) noexcept {
    std::uint64_t word = 0;
    if constexpr (std::endian::native == std::endian::little) {
        std::memcpy(&word, input, sizeof(word));
    } else {
        for (std::size_t index = 0; index < sizeof(word); ++index) {
            word |= std::uint64_t{input[index]} << (index * 8);
        }
    }
    return word;
}

}  // namespace XOS::Val::Detail

#endif  // COMPONENTS_VAL_WIRE_FORMAT_H
