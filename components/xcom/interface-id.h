/**
 * @file interface-id.h
 * @brief Defines the byte representation shared by interface, class and module IDs.
 */

#ifndef XOS_XCOM_INTERFACE_ID_H
#define XOS_XCOM_INTERFACE_ID_H

#include "abi.h"

#if defined(__cplusplus)
#include <compare>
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
     * @brief Compare the UUID bytes in order.
     * @param other UUID to compare.
     * @return The strong ordering of these two UUIDs.
     */
    constexpr auto operator<=>(const XcomId& other) const noexcept = default;
#endif
} XcomId;

#endif  // XOS_XCOM_INTERFACE_ID_H
