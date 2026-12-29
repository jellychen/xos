/**
 * @file menu-branch.h
 * @brief Share menu entries and weak focus targets across the visible popup cascade.
 */

#ifndef XOS_UI_VIEW_X_MENU_BRANCH_H
#define XOS_UI_VIEW_X_MENU_BRANCH_H

#include "menu-window.h"
#include <memory>
#include <vector>

namespace XOS::UI::Detail {

/**
 * @brief Owns the menu model while retaining only weak links to native menu anchors.
 */
struct MenuBranch {
    /**
     * @brief Entries of this level, retaining the original model through shared ownership.
     */
    std::shared_ptr<const std::vector<MenuItem>> items_;

    /**
     * @brief Anchor of the root menu, used to close the whole cascade on activation.
     */
    std::weak_ptr<Element> root_anchor_;

    /**
     * @brief Row whose native child menu is currently shown.
     */
    std::weak_ptr<Element> submenu_anchor_;

    /**
     * @brief Theme applied to each auxiliary window in this menu.
     */
    MenuStyle style_;

    /**
     * @brief Weak reference to the keyboard so the menu branch does not extend its lifetime.
     */
    std::weak_ptr<Element> keyboard_;

    /**
     * @brief Whether keyboard navigation begins on the first enabled command.
     */
    bool select_first_ = false;

    /**
     * @brief Keyboard navigation requests forwarded between menu levels.
     */
    MenuWindow::Navigation navigation_;

    /**
     * @brief Whether rows reserve a leading slot for checkmarks or icons.
     */
    bool has_leading_mark_ = false;
};

}  // namespace XOS::UI::Detail

#endif  // XOS_UI_VIEW_X_MENU_BRANCH_H
