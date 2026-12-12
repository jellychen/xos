/**
 * @file module-descriptor.h
 * @brief Defines the versioned module entry point consumed by the XCOM registry.
 */

#ifndef XOS_XCOM_MODULE_DESCRIPTOR_H
#define XOS_XCOM_MODULE_DESCRIPTOR_H

#include "class-descriptor.h"

/**
 * @brief Describes the immutable set of factories supplied by a module.
 * @details The native entry point exports a pointer to this descriptor for the image lifetime.
 */
typedef struct XcomModule {
    /**
     * @brief ABI version selected for this module.
     */
    uint32_t abi_version_;

    /**
     * @brief Size of this version's descriptor in bytes.
     */
    uint32_t size_;

    /**
     * @brief Unique module ID used to unregister its factories.
     */
    XcomId id_;

    /**
     * @brief Number of entries in the class array.
     */
    uint32_t class_count_;

    /**
     * @brief Borrowed class descriptors, alive during registration.
     */
    const XcomClass* classes_;
} XcomModule;

/**
 * @brief Negotiate an immutable ABI descriptor for the caller.
 * @param abiVersion ABI version requested by the host.
 * @return Module descriptor for that ABI, or null for an unsupported version.
 */
typedef const XcomModule*(XCOM_CALL* XcomModuleEntry)(uint32_t abiVersion)XCOM_NOEXCEPT;

/**
 * @brief Declare a uniquely named plugin entry linked into the host.
 * @param name Identifier passed to the plugin build as XCOM_STATIC_MODULE.
 */
#define XCOM_DECLARE_MODULE(name) \
    XCOM_EXTERN_C const XcomModule* XCOM_CALL name(uint32_t) XCOM_NOEXCEPT

/*
 * A linked plugin needs a distinct symbol so several modules can coexist in one executable.
 * Native libraries each have their own export namespace and use the standard ABI symbol.
 */
#if defined(XCOM_STATIC_MODULE)
#define XCOM_MODULE_ENTRY XCOM_EXTERN_C const XcomModule* XCOM_CALL XCOM_STATIC_MODULE
#else
#define XCOM_MODULE_ENTRY XCOM_EXTERN_C XCOM_EXPORT const XcomModule* XCOM_CALL XcomGetModule
#endif

#endif  // XOS_XCOM_MODULE_DESCRIPTOR_H
