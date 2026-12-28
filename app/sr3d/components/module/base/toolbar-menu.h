/**
 * @file toolbar-menu.h
 * @brief Link each toolbar popup to its trigger and its window action.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_BASE_TOOLBAR_MENU_H
#define APP_SR3D_COMPONENTS_MODULE_BASE_TOOLBAR_MENU_H

#include "state.h"
#include "app/sr3d/event/command.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Share the action and disclosure glyph sizes between object and topology toolbars.
 */
inline constexpr float kToolbarIconSize    = 16;
inline constexpr float kToolbarChevronSize = 12;

/**
 * @brief The project and export actions lose their captions below this window width.
 */
inline constexpr float kCompactToolbarWidth = 1140;

/**
 * @brief Reserve the left workspace picker and the trailing document controls.
 * @param width Window width in logical points.
 * @return Conservative space available to the current mode.
 */
[[nodiscard]] constexpr float ToolbarWidth(float width) noexcept {
    return width - (width < kCompactToolbarWidth ? 410.f : 545.f);
}

/**
 * @brief A toolbar button, its published command and the corresponding popup.
 */
struct ToolbarMenu {
    /*
     * Mounted element id, outgoing window action and model state consumed by the overlay.
     */
    const char* trigger_;
    Command     command_;
    Menu        menu_;
};

/*
 * Stable toolbar routes shared by the two workspaces and the owning window.
 */
inline constexpr ToolbarMenu kEditMoreMenu{"tip-@cadMore", Command::EDIT_MORE_MENU, Menu::EDIT_MORE};
inline constexpr ToolbarMenu kImportMenu{"import", Command::IMPORT_MENU, Menu::IMPORT_SOURCE};
inline constexpr ToolbarMenu kPrimitiveMenu{"add", Command::ADD_MENU, Menu::ADD};
inline constexpr ToolbarMenu kLightMenu{"add-light", Command::LIGHT_MENU, Menu::LIGHT};
inline constexpr ToolbarMenu kPlacementMenu{"place-on-bed", Command::PLACEMENT_MENU, Menu::ALIGN};

/**
 * @brief Locate a popup relative to the actual button in either workspace.
 * @param menu Active popup in this document.
 * @return Toolbar element id or null for popups anchored outside the toolbar.
 */
[[nodiscard]] constexpr const char* ToolbarTrigger(Menu menu) noexcept {
    switch (menu) {
    case kEditMoreMenu.menu_:  return kEditMoreMenu.trigger_;
    case kImportMenu.menu_:    return kImportMenu.trigger_;
    case kPrimitiveMenu.menu_: return kPrimitiveMenu.trigger_;
    case kLightMenu.menu_:     return kLightMenu.trigger_;
    case kPlacementMenu.menu_: return kPlacementMenu.trigger_;
    default:                   return nullptr;
    }
}

}

#endif
