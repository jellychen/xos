/**
 * @file foreground-readiness.h
 * @brief Native readiness arguments that do not fit the three-register foreground gate.
 */

#ifndef MINIOS_ABI_FOREGROUND_READINESS_H
#define MINIOS_ABI_FOREGROUND_READINESS_H

#include <stdint.h>

namespace XOS::MiniOS::Abi {

/**
 * @brief User pointers imported by the owner of the polling thread's address space.
 */
struct ForegroundReadiness {
    /**
     * @brief Input descriptor set for pselect or the pollfd array for ppoll.
     */
    uintptr_t readers_;

    /**
     * @brief Optional output readiness set for pselect.
     */
    uintptr_t writers_;

    /**
     * @brief Optional exceptional condition set for pselect.
     */
    uintptr_t exceptions_;

    /**
     * @brief Optional relative timespec consulted only on the first attempt.
     */
    uintptr_t timeout_;

    /**
     * @brief Optional temporary blocked set installed before sampling any descriptor.
     */
    uintptr_t mask_;
};

}  // namespace XOS::MiniOS::Abi

#endif
