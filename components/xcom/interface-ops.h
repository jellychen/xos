/**
 * @file interface-ops.h
 * @brief Defines the operation table prefix understood by every XCOM interface.
 */

#ifndef XOS_XCOM_INTERFACE_OPS_H
#define XOS_XCOM_INTERFACE_OPS_H

#include "interface-layout.h"

struct XComInterface;

/**
 * @brief Supplies identity and lifetime operations for one XCOM object.
 * @details A custom interface table contains this structure as its first member.
 */
typedef struct XComInterfaceOps {
    /**
     * @brief Acquire one reference to the requested interface or clear the output on failure.
     * @param object Object context from the incoming handle.
     * @param id Borrowed ID of the requested interface.
     * @param result Receives one owned interface reference on success.
     * @return XCOM_OK or an XCOM error.
     */
    XComStatus(XCOM_CALL* query_interface_)(
        void*                 object,
        const XComId*         id,
        struct XComInterface* result) XCOM_NOEXCEPT;

    /**
     * @brief Retain the object's lifetime through any of its interfaces.
     * @param object Object context from the incoming handle.
     * @return Reference count immediately after the operation.
     */
    uint32_t(XCOM_CALL* add_ref_)(void* object) XCOM_NOEXCEPT;

    /**
     * @brief Release one reference and destroy the object when its count reaches zero.
     * @param object Object context from the incoming handle.
     * @return Reference count immediately after the operation.
     */
    uint32_t(XCOM_CALL* release_)(void* object) XCOM_NOEXCEPT;

    /**
     * @brief Immutable layout for generated methods, null for identity-only interfaces.
     */
    const XComInterfaceLayout* layout_;
} XComInterfaceOps;

#endif  // XOS_XCOM_INTERFACE_OPS_H
