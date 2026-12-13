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

}  // namespace XOS::MiniOS::Detail::ForegroundFrame

#endif
