/**
 * @file placement.h
 * @brief Constructs objects and arrays within storage already reserved by the kernel.
 */

#ifndef MINIOS_KERNEL_PLACEMENT_H
#define MINIOS_KERNEL_PLACEMENT_H

#include <stddef.h>

#if __STDC_HOSTED__
#include <new>
#else

/**
 * @brief Constructs a freestanding object at the supplied address.
 * @param storage Aligned storage owned by the caller.
 * @return Original storage address.
 */
inline void* operator new(size_t, void* storage) noexcept {
    return storage;
}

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

#endif
