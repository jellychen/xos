/**
 * @file signal-frame.h
 * @brief AArch64 handler entry and validation of a user signal-return frame.
 */

#ifndef MINIOS_ARCH_ARM64_SIGNAL_FRAME_H
#define MINIOS_ARCH_ARM64_SIGNAL_FRAME_H

#include "abi/signal.h"
#include "arch/arm64/mmu.h"
#include "process/thread.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Maps the executable user trampoline used when a handler returns.
 * @param space Address space being prepared for its initial entry.
 * @param compatAbi True when the restorer should use compatibility rt_sigreturn.
 * @return True when the executable page and trampoline were installed.
 */
[[nodiscard]] bool InstallSignalTrampoline(AddressSpace& space, bool compatAbi) noexcept;

/**
 * @brief Writes one compatible siginfo_t record for a synchronous wait.
 * @param space Calling address space.
 * @param output Checked user destination.
 * @param info Kernel-owned signal metadata.
 * @return True if the destination accepted the full record.
 */
[[nodiscard]] bool
WriteUserSignalInfo(AddressSpace& space, uintptr_t output, const SignalInfo& info) noexcept;

/**
 * @brief Saves the interrupted context in the compatibility AArch64 signal-frame layout.
 * @param thread Selected thread, with its FPSIMD registers live.
 * @param action Handler action.
 * @param info Signal metadata.
 * @param savedMask Signal mask to restore after the handler.
 * @return True when the user stack accepted the frame and the handler is ready.
 */
[[nodiscard]] bool EnterSignalHandler(
    Thread&                  thread,
    const Abi::SignalAction& action,
    const SignalInfo&        info,
    uint64_t                 savedMask) noexcept;

/**
 * @brief Validates and restores a signal frame with user-only CPSR and mapped entry point.
 * @param thread Thread executing a return trampoline.
 * @return True on successful return, false for an invalid or forged frame.
 */
[[nodiscard]] bool ReturnFromSignal(Thread& thread) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
