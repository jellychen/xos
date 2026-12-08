/**
 * @file placement.h
 * @brief Constructs an array within storage already reserved by the kernel.
 */

#ifndef MINIOS_KERNEL_PLACEMENT_H
#define MINIOS_KERNEL_PLACEMENT_H

#include <stddef.h>

/**
 * @brief Provides freestanding placement construction for arrays.
 * @param size Byte count checked by the caller.
 * @param storage Suitably aligned, reserved storage.
 * @return The original storage pointer.
 */
inline void* operator new[](size_t size, void* storage) noexcept {
    static_cast<void>(size);
    return storage;
}

#endif
