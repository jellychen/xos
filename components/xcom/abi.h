/**
 * @file abi.h
 * @brief Defines the calling convention and status codes of the native plugin ABI.
 */

#ifndef XOS_XCOM_ABI_H
#define XOS_XCOM_ABI_H

#include <stddef.h>
#include <stdint.h>

#if defined(__CYGWIN__)
#define XCOM_CALL
#define XCOM_EXPORT __declspec(dllexport)
#elif defined(_WIN32)
#if defined(__GNUC__) && defined(__x86_64__)
#define XCOM_CALL __attribute__((ms_abi))
#else
#define XCOM_CALL __cdecl
#endif
#define XCOM_EXPORT __declspec(dllexport)
#else
#if (defined(__GNUC__) || defined(__clang__)) && defined(__x86_64__)
#define XCOM_CALL __attribute__((sysv_abi))
#elif (defined(__GNUC__) || defined(__clang__)) && defined(__i386__)
#define XCOM_CALL __attribute__((cdecl, regparm(0)))
#else
#define XCOM_CALL
#endif
#if defined(__GNUC__) || defined(__clang__)
#define XCOM_EXPORT __attribute__((visibility("default")))
#else
#define XCOM_EXPORT
#endif
#endif

#if defined(__cplusplus)
#define XCOM_NOEXCEPT noexcept
#define XCOM_EXTERN_C extern "C"
#define XCOM_ABI_ASSERT(test) static_assert((test), "Incompatible XCOM layout: " #test)
#else
#define XCOM_NOEXCEPT
#define XCOM_EXTERN_C extern
#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
#define XCOM_ABI_ASSERT(test) _Static_assert((test), "Incompatible XCOM layout: " #test)
#else
#define XCOM_ABI_ASSERT(test) extern char xcom_abi_layout_check[(test) ? 1 : -1]
#endif
#endif

#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
#define XCOM_HAS_CXX_EXCEPTIONS 1
#else
#define XCOM_HAS_CXX_EXCEPTIONS 0
#endif

/**
 * @brief Fixed-width result of an operation across the native ABI.
 */
typedef int32_t XComStatus;

/**
 * @brief Results of the native ABI.
 */
enum XComStatusCode {
    /**
     * @brief The operation completed.
     */
    XCOM_OK = 0,
    /**
     * @brief An argument violates the operation's contract.
     */
    XCOM_INVALID_ARGUMENT = -1,
    /**
     * @brief The object does not implement the requested interface.
     */
    XCOM_NO_INTERFACE = -2,
    /**
     * @brief The requested module, CID or contract is absent.
     */
    XCOM_NOT_FOUND = -3,
    /**
     * @brief A module, CID or contract is already registered.
     */
    XCOM_ALREADY_REGISTERED = -4,
    /**
     * @brief The descriptor or required interface methods are incompatible.
     */
    XCOM_ABI_MISMATCH = -5,
    /**
     * @brief The loader could not load the image or resolve its entry point.
     */
    XCOM_LOAD_FAILED = -6,
    /**
     * @brief Native dynamic loading is unavailable on this target.
     */
    XCOM_UNSUPPORTED = -7,
    /**
     * @brief A required allocation failed.
     */
    XCOM_OUT_OF_MEMORY = -8,
    /**
     * @brief A component failed during construction.
     */
    XCOM_FACTORY_FAILED = -9,
    /**
     * @brief A factory or interface returned an invalid result.
     */
    XCOM_INVALID_COMPONENT = -10,
    /**
     * @brief Waiting for a service would create a construction cycle.
     */
    XCOM_SERVICE_CYCLE = -11,
    /**
     * @brief The registry has completed shutdown.
     */
    XCOM_SHUTDOWN = -12,
    /**
     * @brief The library opened but has no callable XCOM module entry.
     */
    XCOM_ENTRY_NOT_FOUND = -13,
    /**
     * @brief Multiple classes are available and no class ID or contract was supplied.
     */
    XCOM_AMBIGUOUS_CLASS = -14,
};

#define XCOM_MODULE_SYMBOL "XComGetModule"

#endif  // XOS_XCOM_ABI_H
