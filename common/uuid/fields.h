/**
 * @file fields.h
 * @brief Defines UUID field and variant representations.
 */

#ifndef COMMON_UUID_FIELDS_H
#define COMMON_UUID_FIELDS_H

#include <cstdint>

namespace XOS::Common {

/**
 * @brief Six fields corresponding to Python UUID.fields.
 */
struct UuidFields {
    /**
     * @brief Legacy time fields in network byte order.
     */
    std::uint32_t time_low_ = 0;

    /**
     * @brief Middle 16 bits of the legacy UUID time field.
     */
    std::uint16_t time_mid_ = 0;

    /**
     * @brief High time bits and version nibble in the legacy UUID field layout.
     */
    std::uint16_t time_hi_version_ = 0;

    /**
     * @brief Sequence and variant bytes.
     */
    std::uint8_t clock_seq_hi_variant_ = 0;

    /**
     * @brief Low byte of the clock sequence in the legacy UUID field layout.
     */
    std::uint8_t clock_seq_low_ = 0;

    /**
     * @brief Unsigned 48-bit node value.
     */
    std::uint64_t node_ = 0;
};

/**
 * @brief UUID layout identified by the high bits of its variant byte.
 */
enum class UuidVariant {
    /**
     * @brief Legacy NCS layout.
     */
    RESERVED_NCS,
    /**
     * @brief RFC 9562 layout, previously RFC 4122.
     */
    RFC_9562,
    /**
     * @brief Layout reserved for Microsoft.
     */
    RESERVED_MICROSOFT,
    /**
     * @brief Layout reserved for future assignment.
     */
    RESERVED_FUTURE,
};

/**
 * @brief Status of a platform guarantee against duplicate UUIDs across processes.
 */
enum class SafeUuid {
    /**
     * @brief The implementation provides a cross-process guarantee.
     */
    SAFE,
    /**
     * @brief The platform has reported an unsafe generation mode.
     */
    UNSAFE,
    /**
     * @brief The UUID carries no cross-process safety information.
     */
    UNKNOWN,
};

}  // namespace XOS::Common

#endif  // COMMON_UUID_FIELDS_H
