/**
 * @file session.h
 * @brief Single-owner, software-rendered desktop device.
 */

#ifndef MINIOS_GRAPHICS_SESSION_H
#define MINIOS_GRAPHICS_SESSION_H

#include "abi/syscall.h"
#include "process/task.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Probes the framebuffer and its input devices.
 */
void InitializeGraphicalSession() noexcept;

/**
 * @brief Reports whether the selected virtual machine has a display and input.
 */
#if defined(MINIOS_CONFIGURED) && !MINIOS_MODULE_desktop
[[nodiscard]] constexpr bool HasGraphicalSession() noexcept {
    return false;
}
#else
[[nodiscard]] bool HasGraphicalSession() noexcept;
#endif

/**
 * @brief Releases the display when its owning process exits.
 * @param pid Process that is relinquishing its resources.
 */
void ReleaseGraphicalSession(unsigned pid) noexcept;

/**
 * @brief Presents pixels, acquires ownership or reads graphics input.
 * @param caller Caller with a validated address-space identity.
 * @param call Native graphical device operation.
 * @param args Borrowed syscall arguments.
 * @return Operation result, or a negative ABI status.
 */
[[nodiscard]] int64_t
DispatchGraphics(Process& caller, Abi::Syscall call, const uint64_t* args) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
