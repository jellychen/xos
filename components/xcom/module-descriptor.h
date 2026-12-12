/**
 * @file module-descriptor.h
 * @brief Defines the module entry point consumed by the XCOM registry.
 */

#ifndef XOS_XCOM_MODULE_DESCRIPTOR_H
#define XOS_XCOM_MODULE_DESCRIPTOR_H

#include "class-descriptor.h"

/**
 * @brief Describes the immutable set of factories supplied by a module.
 * @details The native entry point exports a pointer to this descriptor for the image lifetime.
 */
typedef struct XComModule {
    /**
     * @brief Size of the module descriptor in bytes.
     */
    uint32_t size_;

    /**
     * @brief Unique module ID used to unregister its factories.
     */
    XComId id_;

    /**
     * @brief Number of entries in the class array.
     */
    uint32_t class_count_;

    /**
     * @brief Borrowed class descriptors, alive during registration.
     */
    const XComClass* classes_;
} XComModule;

/*
 * XCOM uses naturally aligned 32-bit or 64-bit descriptors. A non-default packing
 * option must be diagnosed while building the module, before dereferencing class records.
 */
XCOM_ABI_ASSERT(sizeof(void*) == 4 || sizeof(void*) == 8);
XCOM_ABI_ASSERT(offsetof(XComClass, contract_count_) == 16);
XCOM_ABI_ASSERT(offsetof(XComClass, contracts_) == (sizeof(void*) == 8 ? 24 : 20));
XCOM_ABI_ASSERT(offsetof(XComClass, create_) == (sizeof(void*) == 8 ? 32 : 24));
XCOM_ABI_ASSERT(sizeof(XComClass) == (sizeof(void*) == 8 ? 40 : 28));
XCOM_ABI_ASSERT(offsetof(XComModule, id_) == 4);
XCOM_ABI_ASSERT(offsetof(XComModule, class_count_) == 20);
XCOM_ABI_ASSERT(offsetof(XComModule, classes_) == 24);
XCOM_ABI_ASSERT(sizeof(XComModule) == 24 + sizeof(void*));

/**
 * @brief Obtain the immutable module descriptor.
 * @return Descriptor valid for the module lifetime, or null on failure.
 */
typedef const XComModule*(XCOM_CALL* XComModuleEntry)(void)XCOM_NOEXCEPT;

/**
 * @brief Declare a uniquely named plugin entry linked into the host.
 * @param name Identifier passed to the plugin build as XCOM_STATIC_MODULE.
 */
#define XCOM_DECLARE_MODULE(name) XCOM_EXTERN_C const XComModule* XCOM_CALL name(void) XCOM_NOEXCEPT

/*
 * A linked plugin needs a distinct symbol so several modules can coexist in one executable.
 * Native libraries each have their own export namespace and use the standard ABI symbol.
 */
#if defined(XCOM_STATIC_MODULE)
#define XCOM_MODULE_ENTRY XCOM_EXTERN_C const XComModule* XCOM_CALL XCOM_STATIC_MODULE
#else
#define XCOM_MODULE_ENTRY XCOM_EXTERN_C XCOM_EXPORT const XComModule* XCOM_CALL XComGetModule
#endif

#endif  // XOS_XCOM_MODULE_DESCRIPTOR_H
