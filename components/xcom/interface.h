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
typedef struct XcomInterface {
    /**
     * @brief Borrowed address of the base prefix in the interface's operation table.
     */
    const XcomInterfaceOps* ops_;

    /**
     * @brief Opaque object address passed back to the operation table.
     */
    void* object_;
} XcomInterface;

#endif  // XOS_XCOM_INTERFACE_H
