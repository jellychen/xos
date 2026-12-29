/**
 * @file bound-menu.h
 * @brief Retain the ordered commands and separators of a registered menu.
 */

#ifndef XOS_UI_VIEW_MODEL_BOUND_MENU_H
#define XOS_UI_VIEW_MODEL_BOUND_MENU_H

#include "bindings.h"

namespace XOS::UI {

/**
 * @brief Retain the ordered commands and separators of a registered menu.
 */
struct Bindings::Menu {
    /**
     * @brief Lookup name used when resolving this entry.
     */
    std::string name_;

    /**
     * @brief Display title presented to the user.
     */
    std::string title_;

    /**
     * @brief Entries retained in their display order.
     */
    std::vector<std::shared_ptr<const Action>> items_;  // null denotes a divider
};

}  // namespace XOS::UI

#endif  // XOS_UI_VIEW_MODEL_BOUND_MENU_H
