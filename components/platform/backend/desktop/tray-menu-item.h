/**
 * @file tray-menu-item.h
 * @brief Describes a selectable tray or menu bar action.
 */

#ifndef NXR_PLATFORM_BACKEND_DESKTOP_TRAY_MENU_ITEM_H
#define NXR_PLATFORM_BACKEND_DESKTOP_TRAY_MENU_ITEM_H

#include <cstdint>
#include <string>

namespace XOS::Platform {

/**
 * @brief Gives a visible menu action its application-defined identifier.
 */
struct TrayMenuItem {
    /**
     * @brief Nonzero identifier unique within this menu.
     */
    std::uint32_t id_;
    /**
     * @brief UTF-8 system menu label.
     */
    std::string label_;
    /**
     * @brief Whether the user can select the item.
     */
    bool enabled_ = true;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_DESKTOP_TRAY_MENU_ITEM_H
