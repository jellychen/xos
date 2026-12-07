/**
 * @file desktop-internal.h
 * @brief Declares system-owned desktop event registrations.
 */

#ifndef NXR_PLATFORM_BACKEND_DESKTOP_INTERNAL_H
#define NXR_PLATFORM_BACKEND_DESKTOP_INTERNAL_H

#include "backend.h"

#include <memory>

namespace XOS::Platform::Internal {

/**
 * @brief Checks whether the current system can register a global shortcut.
 * @return Availability of the service in the current session.
 */
Availability QueryNativeGlobalShortcut();

/**
 * @brief Registers one combination with the operating system.
 * @param shortcut Exact combination.
 * @param signal Thread-safe worker wake callback.
 * @return The owning native token or a registration error.
 */
Result<std::shared_ptr<void>> RegisterNativeGlobalShortcut(
    GlobalShortcut   shortcut,
    ShortcutCallback signal);

/**
 * @brief Checks whether the desktop exposes global input observation.
 * @return Availability of the native listener.
 */
Availability QueryNativeGlobalInput();

/**
 * @brief Observes selected devices through the native, read-only desktop listener.
 * @param device Requested input devices.
 * @param signal Thread-safe event callback.
 * @return Owning native token or a registration error.
 */
Result<std::shared_ptr<void>> ObserveNativeGlobalInput(
    GlobalInputDevice device,
    GlobalInputCallback signal);

/**
 * @brief Checks whether the current system exposes a system tray.
 * @return Availability of the service in the current session.
 */
Availability QueryNativeTray();

/**
 * @brief Creates a system-owned tray or menu bar item.
 * @param options Icon, tooltip and menu.
 * @param signal Thread-safe worker callback.
 * @return The owning native token or an initialization error.
 */
Result<std::shared_ptr<void>> AddNativeTrayItem(
    const TrayItemOptions& options,
    TrayCallback           signal);

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_DESKTOP_INTERNAL_H
