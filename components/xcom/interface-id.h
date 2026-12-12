/**
 * @file interface-id.h
 * @brief Defines the byte representation shared by interface, class and module IDs.
 */

#ifndef XOS_XCOM_INTERFACE_ID_H
#define XOS_XCOM_INTERFACE_ID_H

#include "abi.h"

#if defined(__cplusplus)
#include <compare>
#include <cstddef>
#include <cstring>
#include <type_traits>
#endif

/**
 * @brief Stores a UUID in textual byte order, independent of host endianness.
 */
typedef struct XcomId {
    /**
     * @brief Sixteen bytes in the order written in the UUID string.
     */
    uint8_t bytes_[16];

#if defined(__cplusplus)
    /**
     * @brief Check all sixteen UUID bytes without alignment or aliasing assumptions.
     * @param other UUID to compare.
     * @return True when both UUIDs have identical bytes.
     */
    [[nodiscard]] constexpr bool operator==(const XcomId& other) const noexcept {
        if (std::is_constant_evaluated()) {
            return (*this <=> other) == 0;
        }
        return std::memcmp(bytes_, other.bytes_, sizeof(bytes_)) == 0;
    }

    /**
     * @brief Compare the UUID bytes in order.
     * @param other UUID to compare.
     * @return The strong ordering of these two UUIDs.
     */
    constexpr std::strong_ordering operator<=>(const XcomId& other) const noexcept {
        if (!std::is_constant_evaluated()) {
            return std::memcmp(bytes_, other.bytes_, sizeof(bytes_)) <=> 0;
        }
        for (std::size_t index = 0; index < sizeof(bytes_); ++index) {
            if (bytes_[index] != other.bytes_[index]) {
                return bytes_[index] <=> other.bytes_[index];
            }
        }
        return std::strong_ordering::equal;
    }
#endif
} XcomId;

#endif  // XOS_XCOM_INTERFACE_ID_H
