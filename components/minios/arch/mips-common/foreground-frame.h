/**
 * @file foreground-frame.h
 * @brief Native mips integer register layout shared by syscall and timer entry.
 */

#ifndef MINIOS_ARCH_MIPS_COMMON_FOREGROUND_FRAME_H
#define MINIOS_ARCH_MIPS_COMMON_FOREGROUND_FRAME_H

#include <stdint.h>

namespace XOS::MiniOS::Detail::ForegroundFrame {

/**
 * @brief Frame size in machine words and syscall register offsets.
 */
constexpr unsigned kWords = 33, kNumber = 2, kFirst = 4, kSecond = 5, kThird = 6, kResult = 2;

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
    frame[0]  = top - 16;
    frame[4]  = argument;
    frame[22] = entry;
}

}  // namespace XOS::MiniOS::Detail::ForegroundFrame

#endif
