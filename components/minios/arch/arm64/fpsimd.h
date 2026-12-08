/**
 * @file fpsimd.h
 * @brief Per-thread AArch64 floating-point and Advanced SIMD state.
 */

#ifndef MINIOS_ARCH_ARM64_FPSIMD_H
#define MINIOS_ARCH_ARM64_FPSIMD_H

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief AArch64 user floating-point environment and all 128-bit vector registers.
 */
struct alignas(16) FpsimdContext {
    /**
     * @brief Low and high 64-bit parts of each register from V0 to V31.
     */
    uint64_t vectors_[32][2];

    /**
     * @brief Floating-point control register.
     */
    uint64_t fpcr_;

    /**
     * @brief Floating-point status register.
     */
    uint64_t fpsr_;
};

static_assert(offsetof(FpsimdContext, fpcr_) == 512);
static_assert(offsetof(FpsimdContext, fpsr_) == 520);
static_assert(sizeof(FpsimdContext) == 528);

/**
 * @brief Saves the currently loaded owner's state and installs the next thread's state.
 * @param next Live context with storage valid until it is explicitly discarded.
 * @pre Kernel entry has IRQs masked and compiler-generated kernel code uses only GPRs.
 */
void SwitchFpsimd(FpsimdContext& next) noexcept;

/**
 * @brief Detaches a context whose thread is exiting or replacing its executable.
 * @param context Live or saved context that no longer needs its previous hardware state.
 */
void DiscardFpsimd(const FpsimdContext& context) noexcept;

/**
 * @brief Copies the calling thread's floating-point environment to a new pthread.
 * @param child New thread context whose vector registers have been initialized.
 * @pre The creating thread owns the live hardware state.
 */
void InheritFloatingEnvironment(FpsimdContext& child) noexcept;

/**
 * @brief Copies the current EL0 floating-point and SIMD state into a clone's context.
 * @param child Destination for the live owner's register state.
 */
void CaptureFpsimd(FpsimdContext& child) noexcept;

/**
 * @brief Saves and invalidates the boot CPU's live owner if it is migrating.
 * @param context Context being assigned to a secondary CPU.
 */
void SaveMigratingFpsimd(FpsimdContext& context) noexcept;

/**
 * @brief Loads a secondary CPU's register bank without touching the boot CPU's owner.
 * @param context Saved context selected by the boot scheduler.
 */
void InstallFpsimd(const FpsimdContext& context) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
