/**
 * @file menu-window.h
 * @brief Displays hierarchical desktop menus using nonactivating tool windows.
 */

#ifndef NXR_UI_VIEW_X_MENU_WINDOW_H
#define NXR_UI_VIEW_X_MENU_WINDOW_H

#include "menu-item.h"
#include "menu-style.h"

#include "include/core/SkPoint.h"

#include <optional>
#include <string_view>

namespace XOS::UI {

class Element;

/**
 * @brief Opens and closes an application-defined cascade of desktop menu windows.
 */
class MenuWindow final {
public:

    /**
     * @brief Keyboard traversal and activation routing for menus attached to command bars.
     */
    struct Navigation {
        /**
         * @brief Whether to select the first enabled item on opening.
         */
        bool select_first_ = false;

        /**
         * @brief Whether to select the last enabled item on opening.
         */
        bool select_last_ = false;

        /**
         * @brief Callback for switching between neighboring menu groups.
         */
        std::function<bool(bool forward)> adjacent_;

        /**
         * @brief Callback reporting the selected command.
         */
        std::function<void(std::string_view name)> invoked_;
    };

    /**
     * @brief Open the requested menu with the current input mode.
     * @param anchor Reference point or element for positioning.
     * @param items Entries in display order.
     * @param position Location within the target.
     * @param style Appearance settings for the control.
     * @param navigation Navigation.
     * @return True if the operation succeeds.
     */
    [[nodiscard]] static bool Open(
        Element&               anchor,
        std::vector<MenuItem>  items,
        std::optional<SkPoint> position,
        const MenuStyle&       style,
        Navigation             navigation);

    /**
     * @brief Use the owning window's palette, contrast and motion preferences.
     * @param anchor Reference point or element for positioning.
     * @param items Entries in display order.
     * @param position Location within the target.
     * @return True if the operation succeeds.
     */
    [[nodiscard]] static bool
    Open(Element& anchor, std::vector<MenuItem> items, std::optional<SkPoint> position = {});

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
        std::optional<SkPoint> position,
        const MenuStyle&       style);

    /**
     * @brief Dismiss this anchor's menu and any child menus.
     * @param anchor Owner passed to Open.
     */
    static void Close(const Element& anchor);
};

}

#endif
