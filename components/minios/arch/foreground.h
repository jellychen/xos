/**
 * @file foreground.h
 * @brief Architecture hooks for the portable foreground ELF launcher.
 */

#ifndef MINIOS_ARCH_FOREGROUND_H
#define MINIOS_ARCH_FOREGROUND_H

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief User virtual window and separate executable, data and guarded stack ranges.
 */
constexpr uintptr_t kForegroundBase           = 0x00400000;
constexpr uintptr_t kForegroundCodeEnd        = 0x00408000;
constexpr size_t    kForegroundPageBytes      = 4096;
constexpr unsigned  kForegroundPageCount      = 32;
constexpr unsigned  kForegroundStackFirstPage = 30;

/*
 * Two zero-filled stack pages and one guard. The bottom word of the first
 * mapped page holds errno and follows the private stack across fork.
 */
constexpr unsigned kForegroundStackStride = 3;
static_assert(kForegroundStackFirstPage % kForegroundStackStride == 0);

/**
 * @brief Enables user entry and an initially empty user address window.
 * @return True when the required processor features are available.
 */
[[nodiscard]] bool InitializeForeground() noexcept;

/**
 * @brief Activates or removes one user mapping.
 * @param page Index within the user window.
 * @param backing Kernel address of the page-aligned backing frame, or zero to unmap.
 * @param writable True for a writable mapping.
 * @param executable True for executable instructions.
 */
void SetForegroundPage(unsigned page, uintptr_t backing, bool writable, bool executable) noexcept;

/**
 * @brief Makes loaded code visible to user-mode instruction fetches.
 */
void SynchronizeForegroundCode() noexcept;

/**
 * @brief Disables the watchdog after the foreground program returns.
 */
void DisarmForegroundTimer() noexcept;

/**
 * @brief Loads and runs an executable file from the mounted system image.
 * @param argc Number of tokens including the executable name.
 * @param argv Borrowed console tokens beginning with the image basename.
 */
void RunForegroundProgram(unsigned argc, const char* const* argv) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
