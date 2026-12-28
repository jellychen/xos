/**
 * @file thread-variable.h
 * @brief Native compiler descriptor for a variable using emulated TLS.
 */

#ifndef MINIOS_USER_THREAD_VARIABLE_H
#define MINIOS_USER_THREAD_VARIABLE_H

#include <stddef.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Four native words emitted by the compiler for each thread-local object.
 * @details The template is immutable. Only the slot number is shared and published at runtime.
 */
struct ThreadVariable {
    /**
     * @brief Bytes in one thread's private instance.
     */
    size_t size_;

    /**
     * @brief Required power-of-two alignment in bytes.
     */
    size_t alignment_;

    /**
     * @brief One-based index assigned on first use. Zero denotes an unused descriptor.
     */
    size_t slot_;

    /**
     * @brief Borrowed template bytes, or null for zero initialization.
     */
    const void* initial_;
};

static_assert(sizeof(ThreadVariable) == 4 * sizeof(void*));

}  // namespace XOS::MiniOS::Detail

#endif
