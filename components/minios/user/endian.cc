/**
 * @file endian.cc
 * @brief Fixed-width byte order conversion independent of network support.
 */

#include "user/include/endian.h"

namespace {

/**
 * @brief Reverses bytes only when the requested encoding differs from the target.
 * @tparam Order External byte order from the public header.
 * @tparam Integer Unsigned 16-, 32- or 64-bit integer.
 * @param value Word to convert in either direction.
 * @return Word with the corresponding byte order.
 */
template <int Order, typename Integer>
[[nodiscard]] constexpr Integer Convert(Integer value) noexcept {
    if constexpr (Order == BYTE_ORDER) {
        return value;
    } else if constexpr (sizeof(Integer) == 2) {
        return __builtin_bswap16(value);
    } else if constexpr (sizeof(Integer) == 4) {
        return __builtin_bswap32(value);
    } else {
        static_assert(sizeof(Integer) == 8);
        return __builtin_bswap64(value);
    }
}

}  // namespace

/**
 * @brief Converts a 16-bit integer from big-endian to host order.
 * @param value Input in big-endian order.
 * @return The corresponding word in host order.
 */
extern "C" uint16_t be16toh(uint16_t value) noexcept {
    return Convert<BIG_ENDIAN>(value);
}

/**
 * @brief Converts a 32-bit integer from big-endian to host order.
 * @param value Input in big-endian order.
 * @return The corresponding word in host order.
 */
extern "C" uint32_t be32toh(uint32_t value) noexcept {
    return Convert<BIG_ENDIAN>(value);
}

/**
 * @brief Converts a 64-bit integer from big-endian to host order.
 * @param value Input in big-endian order.
 * @return The corresponding word in host order.
 */
extern "C" uint64_t be64toh(uint64_t value) noexcept {
    return Convert<BIG_ENDIAN>(value);
}

/**
 * @brief Converts a 16-bit integer from host to big-endian order.
 * @param value Input in host order.
 * @return The corresponding word in big-endian order.
 */
extern "C" uint16_t htobe16(uint16_t value) noexcept {
    return Convert<BIG_ENDIAN>(value);
}

/**
 * @brief Converts a 32-bit integer from host to big-endian order.
 * @param value Input in host order.
 * @return The corresponding word in big-endian order.
 */
extern "C" uint32_t htobe32(uint32_t value) noexcept {
    return Convert<BIG_ENDIAN>(value);
}

/**
 * @brief Converts a 64-bit integer from host to big-endian order.
 * @param value Input in host order.
 * @return The corresponding word in big-endian order.
 */
extern "C" uint64_t htobe64(uint64_t value) noexcept {
    return Convert<BIG_ENDIAN>(value);
}

/**
 * @brief Converts a 16-bit integer from little-endian to host order.
 * @param value Input in little-endian order.
 * @return The corresponding word in host order.
 */
extern "C" uint16_t le16toh(uint16_t value) noexcept {
    return Convert<LITTLE_ENDIAN>(value);
}

/**
 * @brief Converts a 32-bit integer from little-endian to host order.
 * @param value Input in little-endian order.
 * @return The corresponding word in host order.
 */
extern "C" uint32_t le32toh(uint32_t value) noexcept {
    return Convert<LITTLE_ENDIAN>(value);
}

/**
 * @brief Converts a 64-bit integer from little-endian to host order.
 * @param value Input in little-endian order.
 * @return The corresponding word in host order.
 */
extern "C" uint64_t le64toh(uint64_t value) noexcept {
    return Convert<LITTLE_ENDIAN>(value);
}

/**
 * @brief Converts a 16-bit integer from host to little-endian order.
 * @param value Input in host order.
 * @return The corresponding word in little-endian order.
 */
extern "C" uint16_t htole16(uint16_t value) noexcept {
    return Convert<LITTLE_ENDIAN>(value);
}

/**
 * @brief Converts a 32-bit integer from host to little-endian order.
 * @param value Input in host order.
 * @return The corresponding word in little-endian order.
 */
extern "C" uint32_t htole32(uint32_t value) noexcept {
    return Convert<LITTLE_ENDIAN>(value);
}

/**
 * @brief Converts a 64-bit integer from host to little-endian order.
 * @param value Input in host order.
 * @return The corresponding word in little-endian order.
 */
extern "C" uint64_t htole64(uint64_t value) noexcept {
    return Convert<LITTLE_ENDIAN>(value);
}
