/**
 * @file foreground-frame.h
 * @brief Native pc integer register layout shared by syscall and timer entry.
 */

#ifndef MINIOS_ARCH_PC_COMMON_FOREGROUND_FRAME_H
#define MINIOS_ARCH_PC_COMMON_FOREGROUND_FRAME_H

#include <stdint.h>

namespace XOS::MiniOS::Detail::ForegroundFrame {

/**
 * @brief Frame size in machine words and syscall register offsets.
 */
#if defined(__x86_64__)
constexpr unsigned kWords = 20, kNumber = 9, kFirst = 5, kSecond = 6, kThird = 7;
#else
constexpr unsigned kWords = 17, kNumber = 9, kFirst = 6, kSecond = 8, kThird = 7;
#endif
constexpr unsigned kResult = kNumber;

/**
 * @brief Saved user stack pointer in a complete native trap frame.
 */
constexpr unsigned kStackPointer = sizeof(uintptr_t) == 8 ? 18 : 15;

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
#if defined(__x86_64__)
    frame[kFirst] = argument;
    frame[15]     = entry;
    frame[16]     = 0x2b;
    frame[17]     = 0x202;
    frame[18]     = top - 8;
    frame[19]     = 0x23;
#else
    frame[0] = frame[1] = 0x23;
    frame[12]           = entry;
    frame[13]           = 0x2b;
    frame[14]           = 0x202;
    frame[15]           = top - 20;
    frame[16]           = 0x23;
    __builtin_memcpy(alias - 16, &argument, sizeof(argument));
#endif
}

/**
 * @brief Enters a nonreturning cleanup routine below the interrupted stack.
 * @param frame Saved user context owned by the scheduler.
 * @param entry Validated user cancellation trampoline.
 */
inline void RedirectCancellation(uintptr_t* frame, uintptr_t entry) noexcept {
#if defined(__x86_64__)
    /*
     * Leave the interrupted function's red zone untouched.
     */
    frame[18] = (frame[18] & ~uintptr_t{15}) - 128 - 8;
    frame[15] = entry;
    frame[17] = 0x202;
#else
    frame[15] = (frame[15] & ~uintptr_t{15}) - 4;
    frame[12] = entry;
    frame[14] = 0x202;
#endif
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
#if defined(__i386__)
    __builtin_memcpy(alias - 12, &arguments, sizeof(arguments));
    __builtin_memcpy(alias - 8, &environment, sizeof(environment));
#else
    frame[kSecond] = arguments;
    frame[kThird]  = environment;
#endif
}

}  // namespace XOS::MiniOS::Detail::ForegroundFrame

#endif
