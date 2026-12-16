/**
 * @file menu-window.h
 * @brief Displays hierarchical desktop menus using nonactivating tool windows.
 */

#ifndef NXR_UI_VIEW_INTERACTION_MENU_WINDOW_H
#define NXR_UI_VIEW_INTERACTION_MENU_WINDOW_H

#include "menu-item.h"
#include "menu-style.h"

#include "include/core/SkPoint.h"

#include <optional>

namespace XOS::UI {

class Element;

/**
 * @brief Opens and closes an application-defined cascade of desktop menu windows.
 */
class MenuWindow final {
public:

    /**
     * @brief Show entries from a point in a visible element, or below the element.
     * @param anchor Hosted owner that retains keyboard focus.
     * @param items Owned tree of commands, separators and child menus.
     * @param position Optional origin in the anchor's own logical coordinates.
     * @param style Size and colors shared by every visible menu level.
     * @return True when the first menu was placed.
     */
    [[nodiscard]] static bool Open(
        Element&               anchor,
        std::vector<MenuItem>  items,
        std::optional<SkPoint> position = {},
        const MenuStyle&       style    = {});

    /**
     * @brief Dismiss this anchor's menu and any child menus.
     * @param anchor Owner passed to Open.
     */
    static void Close(const Element& anchor);
};

}

#endif
