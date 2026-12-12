/**
 * @file interface-layout.h
 * @brief Describes a compiler-independent interface and its method lookup operation.
 */

#ifndef XOS_XCOM_INTERFACE_LAYOUT_H
#define XOS_XCOM_INTERFACE_LAYOUT_H

#include "interface-id.h"

struct XComInterfaceOps;

/**
 * @brief Immutable metadata shared by every instance of a generated interface.
 * @details The provider owns this record and its function table for the module lifetime.
 */
typedef struct XComInterfaceLayout {
    /**
     * @brief Public interface identity, independent of method ordering.
     */
    XComId id_;

    /**
     * @brief Digest of the complete ordered interface declaration.
     */
    XComId signature_;

    /**
     * @brief Find the storage of one function pointer by its complete method signature.
     * @param operations Original table prefix for this interface.
     * @param method Method identity generated from the IID, name and native types.
     * @return Borrowed address of a function pointer field, or null if absent.
     */
    const void*(XCOM_CALL* find_)(const struct XComInterfaceOps* operations, const XComId* method)
        XCOM_NOEXCEPT;
} XComInterfaceLayout;

XCOM_ABI_ASSERT(offsetof(XComInterfaceLayout, find_) == 32);
XCOM_ABI_ASSERT(sizeof(XComInterfaceLayout) == 32 + sizeof(void*));

#endif  // XOS_XCOM_INTERFACE_LAYOUT_H
