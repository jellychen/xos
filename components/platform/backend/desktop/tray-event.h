/**
 * @file tray-event.h
 * @brief Reports system tray activations and menu selections.
 */

#ifndef NXR_PLATFORM_BACKEND_DESKTOP_TRAY_EVENT_H
#define NXR_PLATFORM_BACKEND_DESKTOP_TRAY_EVENT_H

#include <cstdint>
#include <functional>
#include <optional>

namespace XOS::Platform {

/**
 * @brief Explains why the system tray callback ran.
 */
enum class TrayEventKind {
    /**
     * @brief The user activated the tray item.
     */
    ACTIVATED,
    /**
     * @brief The user selected an enabled menu action.
     */
    MENU_ACTION
};

/**
 * @brief Delivers a tray interaction to the caller.
 */
struct TrayEvent {
    /**
     * @brief Type of user interaction.
     */
    TrayEventKind kind_;
    /**
     * @brief Selected menu identifier, absent for a direct activation.
     */
    std::optional<std::uint32_t> menu_id_;
};

/**
 * @brief Receives a tray event on the platform backend worker.
 */
using TrayCallback = std::function<void(const TrayEvent&)>;

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_DESKTOP_TRAY_EVENT_H
