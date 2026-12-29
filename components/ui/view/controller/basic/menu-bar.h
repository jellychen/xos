/**
 * @file menu-bar.h
 * @brief Present bound menus in a window menu bar.
 */

#ifndef XOS_UI_VIEW_CONTROLLER_BASIC_MENU_BAR_H
#define XOS_UI_VIEW_CONTROLLER_BASIC_MENU_BAR_H

#include "command-bar.h"

namespace XOS::UI {

#if !defined(XOS_UI_DISABLE_VIEW_MENU_BAR)
/**
 * @brief Command bar specialized for opening groups of menu actions.
 */
class MenuBar final : public CommandBar {
public:

    /**
     * @brief Initialize the menu bar.
     */
    MenuBar() : CommandBar(true) {
    }

    /**
     * @brief Populate the menu bar from registered menu names.
     * @param scope Scope for menus.
     * @param names Registered names in display order.
     * @param error Receives diagnostic text on failure.
     * @return True if the change to menus was accepted.
     */
    bool SetMenus(const Bindings& scope, std::string_view names, std::string* error = nullptr) {
        return SetItems(scope, names, error);
    }

    /**
     * @brief Show the requested menu from the bound menu bar.
     * @param name Name used for lookup.
     * @return True if the operation succeeds.
     */
    bool OpenMenu(std::string_view name) {
        return OpenGroup(name);
    }
};
#endif

}  // namespace XOS::UI

#endif  // XOS_UI_VIEW_CONTROLLER_BASIC_MENU_BAR_H
