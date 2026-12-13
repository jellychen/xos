/**
 * @file fpsimd.cc
 * @brief Ownership of the live FP/SIMD register bank on the boot Arm64 CPU and explicit worker
 * handoff.
 */

#include "arch/arm64/fpsimd.h"

extern "C" {

/**
 * @brief Stores the full live FP/SIMD register bank in the owner's memory.
 * @param context Aligned writable context.
 */
void MiniOSSaveFpsimd(XOS::MiniOS::Detail::FpsimdContext* context) noexcept;

/**
 * @brief Reads the hardware FPCR and FPSR into a new thread's saved state.
 * @param context Writable context.
 */
void MiniOSReadFloatingEnvironment(XOS::MiniOS::Detail::FpsimdContext* context) noexcept;

/**
 * @brief Loads saved user FP/SIMD registers from kernel memory.
 * @param context Aligned readable context.
 * @details The Arm64 kernel's general-register-only calling convention keeps no live SIMD values.
 */
void MiniOSLoadFpsimd(const XOS::MiniOS::Detail::FpsimdContext* context) noexcept;
}

namespace XOS::MiniOS::Detail {

namespace {

constinit FpsimdContext* g_owner = nullptr;

}  // namespace

/**
 * @brief Changes the live owner only when a different user thread is about to run.
 * @param next Context of the selected thread.
 */
void SwitchFpsimd(FpsimdContext& next) noexcept {
    if (g_owner == &next) {
        return;
    }
    if (g_owner != nullptr) {
        MiniOSSaveFpsimd(g_owner);
    }
    MiniOSLoadFpsimd(&next);
    g_owner = &next;
}

/**
 * @brief Invalidates the live owner before the underlying thread slot or image is reused.
 * @param context Retired context.
 */
void DiscardFpsimd(const FpsimdContext& context) noexcept {
    if (g_owner == &context) {
        g_owner = nullptr;
    }
}

/**
 * @brief Initializes the child's rounding controls and exception flags from its creator.
 * @param child Context of the new thread.
 */
void InheritFloatingEnvironment(FpsimdContext& child) noexcept {
    MiniOSReadFloatingEnvironment(&child);
}

/**
 * @brief Snapshots the live register bank without changing its current owner.
 * @param child Destination for the cloned registers.
 */
void CaptureFpsimd(FpsimdContext& child) noexcept {
    MiniOSSaveFpsimd(&child);
}

/**
 * @brief Saves the live boot CPU owner before another CPU consumes it.
 * @param context Context to transfer.
 */
void SaveMigratingFpsimd(FpsimdContext& context) noexcept {
    if (g_owner == &context) {
        MiniOSSaveFpsimd(&context);
        g_owner = nullptr;
    }
}

/**
 * @brief Installs the explicit mailbox state on this worker CPU.
 * @param context Saved vector state.
 */
void InstallFpsimd(const FpsimdContext& context) noexcept {
    MiniOSLoadFpsimd(&context);
}

}  // namespace XOS::MiniOS::Detail
