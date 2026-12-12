/**
 * @file interface.h
 * @brief Defines a C ABI interface handle and the canonical base interface ID.
 */

#ifndef XOS_XCOM_INTERFACE_H
#define XOS_XCOM_INTERFACE_H

#include "interface-ops.h"

/**
 * @brief Identifies the canonical base interface from any interface on an object.
 */
#define XCOM_SUPPORTS_ID_INIT \
    {                         \
        {0x00,                \
         0x00, 0x00,                \
         0x00, 0x00,                \
         0x00, 0x00,                \
         0x00, 0xc0,                \
         0x00, 0x00,                \
         0x00, 0x00,                \
         0x00, 0x00,                \
         0x46} \
}

/**
 * @brief Pairs an interface operation table with the object on which it operates.
 * @details A zero-initialized handle is empty. Copying the fields does not add a reference.
 */
typedef struct XComInterface {
    /**
     * @brief Borrowed address of the base prefix in the interface's operation table.
     */
    const XComInterfaceOps* ops_;

    /**
     * @brief Opaque object address passed back to the operation table.
     */
    void* object_;
} XComInterface;

/*
 * Both C and C++ callers depend on this prefix before any optional method can be used.
 * Reject incompatible pointer representations and packing in the consuming translation unit.
 */
XCOM_ABI_ASSERT(sizeof(XComId) == 16);
XCOM_ABI_ASSERT(sizeof(XComStatus) == 4);
XCOM_ABI_ASSERT(offsetof(XComInterfaceOps, query_interface_) == 0);
XCOM_ABI_ASSERT(offsetof(XComInterfaceOps, add_ref_) == sizeof(void*));
XCOM_ABI_ASSERT(offsetof(XComInterfaceOps, release_) == 2 * sizeof(void*));
XCOM_ABI_ASSERT(offsetof(XComInterfaceOps, layout_) == 3 * sizeof(void*));
XCOM_ABI_ASSERT(sizeof(XComInterfaceOps) == 4 * sizeof(void*));
XCOM_ABI_ASSERT(offsetof(XComInterface, object_) == sizeof(void*));
XCOM_ABI_ASSERT(sizeof(XComInterface) == 2 * sizeof(void*));
#if defined(__cplusplus)
XCOM_ABI_ASSERT(alignof(XComInterface) == alignof(void*));
XCOM_ABI_ASSERT(alignof(XComInterfaceOps) == alignof(void*));
#endif

#endif  // XOS_XCOM_INTERFACE_H
