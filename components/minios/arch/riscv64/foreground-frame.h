/**
 * @file foreground-frame.h
 * @brief RV64 integer trap frame shared by the owner and worker harts.
 */

#ifndef MINIOS_ARCH_RISCV64_FOREGROUND_FRAME_H
#define MINIOS_ARCH_RISCV64_FOREGROUND_FRAME_H

#include <stdint.h>

namespace XOS::MiniOS::Detail::ForegroundFrame {

/*
 * Slot zero stores the PC. The remaining slots match the architectural
 * register numbers. The foreground ABI reserves tp for the running hart.
 */
constexpr unsigned kWords        = 32;
constexpr unsigned kStackPointer = 2;
constexpr unsigned kNumber       = 17;
constexpr unsigned kFirst        = 10;
constexpr unsigned kSecond       = 11;
constexpr unsigned kThird        = 12;
constexpr unsigned kResult       = kFirst;
static_assert(kWords * sizeof(uintptr_t) == 256);

/**
 * @brief Checks the ELF64 flags before mapping a native program.
 * @param image Validated little-endian ELF64 header, possibly unaligned.
 * @return True for the integer LP64 ABI with optional compressed instructions.
 */
[[nodiscard]] inline bool SupportsExecutable(const unsigned char* image) noexcept {
    constexpr unsigned kFlags = 48;
    return image[kFlags] <= 1 && !image[kFlags + 1] && !image[kFlags + 2] && !image[kFlags + 3];
}

/**
 * @brief Constructs a user entry frame with the required 16-byte stack alignment.
 * @param frame Zeroed private register area.
 * @param entry Validated ELF entry or trampoline.
 * @param argument Initial value of a0.
 * @param top Virtual top of the new stack.
 * @param alias Kernel alias unused by the register calling convention.
 */
inline void Initialize(
    uintptr_t*                      frame,
    uintptr_t                       entry,
    uintptr_t                       argument,
    uintptr_t                       top,
    [[maybe_unused]] unsigned char* alias) noexcept {
    frame[0]             = entry;
    frame[kStackPointer] = top & ~uintptr_t{15};
    frame[kFirst]        = argument;
}

/**
 * @brief Enters a nonreturning cleanup callback on the interrupted stack.
 * @param frame Suspended user registers.
 * @param entry Checked cancellation trampoline.
 */
inline void RedirectCancellation(uintptr_t* frame, uintptr_t entry) noexcept {
    frame[kStackPointer] &= ~uintptr_t{15};
    frame[0] = entry;
}

/**
 * @brief Completes the three-argument process startup convention.
 * @param frame New user frame.
 * @param arguments User argument vector.
 * @param environment User environment vector.
 * @param alias Unused stack alias.
 */
inline void SetVectors(
    uintptr_t*                      frame,
    uintptr_t                       arguments,
    uintptr_t                       environment,
    [[maybe_unused]] unsigned char* alias) noexcept {
    frame[kSecond] = arguments;
    frame[kThird]  = environment;
}

}  // namespace XOS::MiniOS::Detail::ForegroundFrame

#endif
