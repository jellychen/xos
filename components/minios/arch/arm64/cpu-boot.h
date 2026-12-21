/**
 * @file cpu-boot.h
 * @brief Secondary boot ABI and cold affinity indexing for Arm virt.
 */

#ifndef MINIOS_ARCH_ARM64_CPU_BOOT_H
#define MINIOS_ARCH_ARM64_CPU_BOOT_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Cold firmware and startup data, passed directly to MiniOSSecondaryEntry.
 */
struct CpuBoot {
    /**
     * @brief Aligned stack pointer read by the assembly entry before it can use a stack.
     */
    uintptr_t stack_top_;

    /**
     * @brief Dense CPU index read by the assembly entry next to the stack pointer.
     */
    unsigned index_;

    /**
     * @brief One-based bucket and chain indices for MPIDR lookup during GIC setup.
     */
    unsigned affinity_head_;

    /**
     * @brief Next CPU index in the affinity lookup bucket.
     */
    unsigned affinity_next_;

    /**
     * @brief Release/acquire flag set once the CPU can run a slice.
     */
    bool online_;
};

}  // namespace XOS::MiniOS::Detail

#endif
