/**
 * @file tray-item-options.h
 * @brief Configures system tray and menu bar items.
 */

#ifndef NXR_PLATFORM_BACKEND_DESKTOP_TRAY_ITEM_OPTIONS_H
#define NXR_PLATFORM_BACKEND_DESKTOP_TRAY_ITEM_OPTIONS_H

#include "tray-menu-item.h"

#include <filesystem>
#include <string>
#include <vector>

namespace XOS::Platform {

/**
 * @brief Supplies the icon, tooltip and actions for one system tray item.
 */
struct TrayItemOptions {
    /**
     * @brief Local icon file. An empty path selects a system or application icon.
     */
    std::filesystem::path icon_;
    /**
     * @brief UTF-8 pointer tooltip and accessibility label.
     */
    std::string tooltip_;
    /**
     * @brief Actions shown by the system in the given order.
     */
    std::vector<TrayMenuItem> menu_;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_DESKTOP_TRAY_ITEM_OPTIONS_H
