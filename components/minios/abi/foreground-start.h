/**
 * @file foreground-start.h
 * @brief Startup payload copied by the kernel into the new thread's stack.
 */

#ifndef MINIOS_ABI_FOREGROUND_START_H
#define MINIOS_ABI_FOREGROUND_START_H

#include <stdint.h>

namespace XOS::MiniOS::Abi {

/**
 * @brief Native callback metadata transferred before a thread becomes runnable.
 */
struct ForegroundStart {
    /**
     * @brief User callback invoked by the native entry trampoline.
     */
    uintptr_t callback_;

    /**
     * @brief Opaque argument forwarded unchanged to the callback.
     */
    uintptr_t argument_;

    /**
     * @brief Bit zero requests detachment. Upper bits hold priority plus one, or zero to inherit.
     */
    uintptr_t options_;
};

}  // namespace XOS::MiniOS::Abi

#endif
