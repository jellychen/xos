/**
 * @file class-descriptor.h
 * @brief Defines a factory and its class registration in the native ABI.
 */

#ifndef XOS_XCOM_CLASS_DESCRIPTOR_H
#define XOS_XCOM_CLASS_DESCRIPTOR_H

#include "interface.h"

/**
 * @brief Construct an object and return one owning reference for the requested interface.
 * @param id Borrowed interface ID.
 * @param result Output for the interface, cleared on failure.
 * @return XCOM_OK or a construction or interface error.
 */
typedef XcomStatus(XCOM_CALL* XcomFactory)(const XcomId* id, XcomInterface* result) XCOM_NOEXCEPT;

/**
 * @brief Lists the immutable registration details for one constructible class.
 */
typedef struct XcomClass {
    /**
     * @brief Unique class ID used to find the factory.
     */
    XcomId id_;

    /**
     * @brief Number of optional contract aliases.
     */
    uint32_t contract_count_;

    /**
     * @brief Array of borrowed NUL-terminated aliases, or null when the count is zero.
     */
    const char* const* contracts_;

    /**
     * @brief Factory that may construct instances concurrently and reenter the host.
     */
    XcomFactory create_;
} XcomClass;

#endif  // XOS_XCOM_CLASS_DESCRIPTOR_H
