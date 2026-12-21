/**
 * @file err.h
 * @brief Compatibility error pointer encoding for freestanding C drivers.
 */

#ifndef MINIOS_COMPAT_DRIVER_ERR_H
#define MINIOS_COMPAT_DRIVER_ERR_H

#include "types.h"
#include "errno.h"

#define ERR_PTR(error) ((void*)(intptr_t)(error))
#define PTR_ERR(pointer) ((long)(intptr_t)(pointer))
#define IS_ERR(pointer) ((uintptr_t)(pointer) >= (uintptr_t)-4095)
#define IS_ERR_OR_NULL(pointer) (!(pointer) || IS_ERR(pointer))

/**
 * @brief Converts a single evaluated error pointer to errno, or zero on success.
 */
static inline int PTR_ERR_OR_ZERO(const void* pointer) {
    return IS_ERR(pointer) ? (int)PTR_ERR(pointer) : 0;
}

#endif
