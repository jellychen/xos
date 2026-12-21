/**
 * @file foreground-frame.h
 * @brief Native arm integer register layout shared by syscall and timer entry.
 */

#ifndef MINIOS_ARCH_ARM_COMMON_FOREGROUND_FRAME_H
#define MINIOS_ARCH_ARM_COMMON_FOREGROUND_FRAME_H

#include <stdint.h>

namespace XOS::MiniOS::Detail::ForegroundFrame {

/**
 * @brief Frame size in machine words and syscall register offsets.
 */
constexpr unsigned kWords = 17, kNumber = 12, kFirst = 0, kSecond = 1, kThird = 2, kResult = 0;

/**
 * @brief Saved user stack pointer in a complete native trap frame.
 */
constexpr unsigned kStackPointer = 13;

/**
 * @brief Builds an initial user return frame from zeroed storage.
 * @param frame Private kernel register buffer.
 * @param entry Validated user code address.
 * @param argument First native argument.
 * @param top Aligned user stack limit.
 * @param alias Kernel alias immediately past the last stack byte.
 */
inline void Initialize(
    uintptr_t*                      frame,
    uintptr_t                       entry,
    uintptr_t                       argument,
    uintptr_t                       top,
    [[maybe_unused]] unsigned char* alias) noexcept {
    frame[0]  = argument;
    frame[13] = top;
    frame[15] = entry & ~uintptr_t{1};
    frame[16] = entry & 1 ? 0x70 : 0x50;
}

/**
 * @brief Enters a nonreturning cleanup routine below the interrupted stack.
 * @param frame Saved user context owned by the scheduler.
 * @param entry Validated user cancellation trampoline.
 */
inline void RedirectCancellation(uintptr_t* frame, uintptr_t entry) noexcept {
    frame[13] &= ~uintptr_t{7};
    frame[15] = entry & ~uintptr_t{1};
    frame[16] = entry & 1 ? 0x70 : 0x50;
}

/**
 * @brief Supplies the two native startup vectors after initializing argc.
 * @param frame New user register frame.
 * @param arguments Virtual argv address.
 * @param environment Virtual envp address.
 * @param alias Kernel alias just above the argument spill area.
 */
inline void SetVectors(
    [[maybe_unused]] uintptr_t*     frame,
    uintptr_t                       arguments,
    uintptr_t                       environment,
    [[maybe_unused]] unsigned char* alias) noexcept {
    frame[kSecond] = arguments;
    frame[kThird]  = environment;
}

}  // namespace XOS::MiniOS::Detail::ForegroundFrame

#endif
