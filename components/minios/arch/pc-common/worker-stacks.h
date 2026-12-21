/**
 * @file worker-stacks.h
 * @brief Independent PC worker continuations and bootstrap stacks.
 */

#ifndef MINIOS_ARCH_PC_COMMON_WORKER_STACKS_H
#define MINIOS_ARCH_PC_COMMON_WORKER_STACKS_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Privilege transitions use a private trap area and a separate bootstrap stack.
 * @details Entry assembly masks the trap pointer down to a 512-byte boundary.
 */
struct alignas(512) WorkerStacks {
    /**
     * @brief Trap stack with the suspended continuation stored at its base.
     */
    uint8_t trap_[512];

    /**
     * @brief Kernel stack installed during secondary startup.
     */
    uint8_t stack_[1024];
};

}  // namespace XOS::MiniOS::Detail

#endif
