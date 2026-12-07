/**
 * @file desktop-internal.cc
 * @brief Supplies unsupported results for targets without native desktop integrations.
 */

#include "desktop-internal.h"
#include "backend-internal.h"

namespace XOS::Platform::Internal {

#ifndef NXR_PLATFORM_HAS_GLOBAL_INPUT
/**
 * @brief Reports that this target cannot observe global input.
 * @return Unsupported capability.
 */
Availability QueryNativeGlobalInput() {
    return Availability::UNSUPPORTED;
}

/**
 * @brief Rejects observation on targets without a desktop listener.
 * @param device Devices that would be observed.
 * @param signal Callback, which is never invoked.
 * @return Unsupported operation error.
 */
Result<std::shared_ptr<void>> ObserveNativeGlobalInput(
    [[maybe_unused]] GlobalInputDevice device,
    [[maybe_unused]] GlobalInputCallback signal) {
    return Unsupported();
}
#endif

#ifndef NXR_PLATFORM_HAS_GLOBAL_SHORTCUT
// Keep the portable entry points linkable on targets that do not register global shortcuts.

/**
 * @brief Reports global shortcut support for a target with no native registration provider.
 * @return Unsupported capability.
 */
Availability QueryNativeGlobalShortcut() {
    return Availability::UNSUPPORTED;
}

/**
 * @brief Rejects shortcut registration because this target has no native provider.
 * @param shortcut Requested combination, left unregistered.
 * @param signal Callback, which is never invoked on this path.
 * @return An unsupported error without an owning registration.
 */
Result<std::shared_ptr<void>> RegisterNativeGlobalShortcut(
    [[maybe_unused]] GlobalShortcut   shortcut,
    [[maybe_unused]] ShortcutCallback signal) {
    return Unsupported();
}
#endif

#ifndef NXR_PLATFORM_HAS_SYSTEM_TRAY
// Keep the portable entry points linkable on targets without a system tray provider.

/**
 * @brief Reports tray support for a target with no native tray provider.
 * @return Unsupported capability.
 */
Availability QueryNativeTray() {
    return Availability::UNSUPPORTED;
}

/**
 * @brief Rejects tray creation because this target has no native tray provider.
 * @param options Requested icon, tooltip and menu, left unpublished.
 * @param signal Callback, which is never invoked on this path.
 * @return An unsupported error without an owning tray item.
 */
Result<std::shared_ptr<void>> AddNativeTrayItem(
    [[maybe_unused]] const TrayItemOptions& options,
    [[maybe_unused]] TrayCallback           signal) {
    return Unsupported();
}
#endif

}  // namespace XOS::Platform::Internal
