/**
 * @file endian.h
 * @brief Decodes fixed-width binary scalars without alignment or host byte-order requirements.
 */

#ifndef COMMON_MEMORY_ENDIAN_H
#define COMMON_MEMORY_ENDIAN_H

#include "../numerics/checked-math.h"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <type_traits>

namespace XOS::Common {
namespace Detail {

/**
 * @brief Numeric scalar supported by the binary readers.
 * @tparam T Candidate value type. Floating-point types must have an IEEE representation.
 */
template <class T>
concept BinaryScalar =
    (sizeof(T) == 1 || sizeof(T) == 2 || sizeof(T) == 4 || sizeof(T) == 8) &&
    (Integer<T> || (std::floating_point<T> && std::numeric_limits<T>::is_iec559 &&
                    (sizeof(T) == 4 || sizeof(T) == 8)));

/**
 * @brief Unsigned integer with the same representation width as a scalar.
 * @tparam T Binary scalar type.
 */
template <BinaryScalar T>
using EndianBits = std::conditional_t<
    sizeof(T) == 1,
    std::uint8_t,
    std::conditional_t<
        sizeof(T) == 2,
        std::uint16_t,
        std::conditional_t<sizeof(T) == 4, std::uint32_t, std::uint64_t>>>;

/**
 * @brief Read the first scalar from a bounded byte span.
 * @tparam T Scalar value type.
 * @tparam LittleEndian True when the least significant byte appears first.
 * @param bytes Input bytes in the requested byte order.
 * @return Decoded scalar, or an empty optional if the span is too short.
 */
template <BinaryScalar T, bool LittleEndian>
[[nodiscard]] constexpr std::optional<T> ReadEndian(std::span<const std::uint8_t> bytes) noexcept {
    if (bytes.size() < sizeof(T)) {
        return std::nullopt;
    }

    // Accumulate at the widest supported size, then preserve the exact signed or IEEE bit pattern.
    std::uint64_t bits = 0;
    for (std::size_t index = 0; index < sizeof(T); ++index) {
        // Visit bytes in descending significance so the next byte always occupies the low bits.
        const auto offset = LittleEndian ? sizeof(T) - index - 1 : index;
        bits              = (bits << 8) | bytes[offset];
    }
    return std::bit_cast<T>(static_cast<EndianBits<T>>(bits));
}

}  // namespace Detail

/**
 * @brief Read a scalar with its least significant byte first.
 * @tparam T Integer or IEEE floating-point scalar to decode.
 * @param bytes Byte span beginning at the scalar.
 * @return Decoded scalar, or an empty optional if it is incomplete.
 */
template <Detail::BinaryScalar T>
[[nodiscard]] constexpr std::optional<T> ReadLittleEndian(
    std::span<const std::uint8_t> bytes) noexcept {
    return Detail::ReadEndian<T, true>(bytes);
}

/**
 * @brief Read a scalar with its most significant byte first.
 * @tparam T Integer or IEEE floating-point scalar to decode.
 * @param bytes Byte span beginning at the scalar.
 * @return Decoded scalar, or an empty optional if it is incomplete.
 */
template <Detail::BinaryScalar T>
[[nodiscard]] constexpr std::optional<T> ReadBigEndian(
    std::span<const std::uint8_t> bytes) noexcept {
    return Detail::ReadEndian<T, false>(bytes);
}

}  // namespace XOS::Common

#endif  // COMMON_MEMORY_ENDIAN_H
