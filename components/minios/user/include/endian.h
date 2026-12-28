/**
 * @file endian.h
 * @brief Integer byte order and fixed-width conversion functions.
 */

#ifndef MINIOS_USER_ENDIAN_H
#define MINIOS_USER_ENDIAN_H

#include "user/include/features.h"

#include <stdint.h>

/*
 * Compiler target constants keep these tests usable in preprocessing directives.
 */
#define LITTLE_ENDIAN __ORDER_LITTLE_ENDIAN__
#define BIG_ENDIAN __ORDER_BIG_ENDIAN__
#define BYTE_ORDER __BYTE_ORDER__

#if BYTE_ORDER != LITTLE_ENDIAN && BYTE_ORDER != BIG_ENDIAN
#error Unsupported native integer byte order
#endif

MINIOS_POSIX_BEGIN

/**
 * @brief Converts a 16-bit integer from big-endian to host order.
 * @param value Input in big-endian order.
 * @return The corresponding word in host order.
 */
uint16_t be16toh(uint16_t value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Converts a 32-bit integer from big-endian to host order.
 * @param value Input in big-endian order.
 * @return The corresponding word in host order.
 */
uint32_t be32toh(uint32_t value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Converts a 64-bit integer from big-endian to host order.
 * @param value Input in big-endian order.
 * @return The corresponding word in host order.
 */
uint64_t be64toh(uint64_t value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Converts a 16-bit integer from host to big-endian order.
 * @param value Input in host order.
 * @return The corresponding word in big-endian order.
 */
uint16_t htobe16(uint16_t value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Converts a 32-bit integer from host to big-endian order.
 * @param value Input in host order.
 * @return The corresponding word in big-endian order.
 */
uint32_t htobe32(uint32_t value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Converts a 64-bit integer from host to big-endian order.
 * @param value Input in host order.
 * @return The corresponding word in big-endian order.
 */
uint64_t htobe64(uint64_t value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Converts a 16-bit integer from little-endian to host order.
 * @param value Input in little-endian order.
 * @return The corresponding word in host order.
 */
uint16_t le16toh(uint16_t value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Converts a 32-bit integer from little-endian to host order.
 * @param value Input in little-endian order.
 * @return The corresponding word in host order.
 */
uint32_t le32toh(uint32_t value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Converts a 64-bit integer from little-endian to host order.
 * @param value Input in little-endian order.
 * @return The corresponding word in host order.
 */
uint64_t le64toh(uint64_t value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Converts a 16-bit integer from host to little-endian order.
 * @param value Input in host order.
 * @return The corresponding word in little-endian order.
 */
uint16_t htole16(uint16_t value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Converts a 32-bit integer from host to little-endian order.
 * @param value Input in host order.
 * @return The corresponding word in little-endian order.
 */
uint32_t htole32(uint32_t value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Converts a 64-bit integer from host to little-endian order.
 * @param value Input in host order.
 * @return The corresponding word in little-endian order.
 */
uint64_t htole64(uint64_t value) MINIOS_POSIX_NOEXCEPT;

MINIOS_POSIX_END
#endif
