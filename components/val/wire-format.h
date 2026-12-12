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
#include <limits>

namespace XOS::Val::Detail {

/**
 * @brief Check the target's binary64 representation, including its word order.
 * @tparam Float Floating-point type used for a Val number.
 * @return True when bit conversion preserves the V1 layout.
 */
template <class Float>
[[nodiscard]] constexpr bool HasWireNumber() noexcept {
    if constexpr (
        sizeof(Float) == sizeof(std::uint64_t) && std::numeric_limits<Float>::is_iec559 &&
        std::numeric_limits<Float>::digits == 53) {
        return std::bit_cast<std::uint64_t>(Float{1}) == UINT64_C(0x3ff0000000000000);
    }
    return false;
}

/**
 * @brief All codec entry points and the system query use the same target capabilities.
 * @details Finite-only math can discard the validation of non-finite wire values.
 */
#if defined(XOS_VAL_DISABLE_CODEC) || defined(__FAST_MATH__) || defined(_M_FP_FAST) || \
    (defined(__FINITE_MATH_ONLY__) && __FINITE_MATH_ONLY__ > 0)
inline constexpr bool kWireSupported = false;
#else
inline constexpr bool kWireSupported =
    HasWireNumber<double>() && (sizeof(std::size_t) == 4 || sizeof(std::size_t) == 8);
#endif

/**
 * @brief Avoid instantiating an invalid bit cast on targets with a different double width.
 * @tparam To Destination scalar type.
 * @tparam From Source scalar type.
 * @param value Number or its wire bits.
 * @return Converted bits on supported targets. Unsupported calls exit before conversion.
 */
template <class To, class From>
[[nodiscard]] constexpr To WireNumberCast(From value) noexcept {
    if constexpr (sizeof(To) == sizeof(From)) {
        return std::bit_cast<To>(value);
    }
    return {};
}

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
