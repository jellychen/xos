/**
 * @file menu-item.h
 * @brief Describes a selectable item, separator or submenu in a native menu window.
 */

#ifndef NXR_UI_VIEW_X_MENU_ITEM_H
#define NXR_UI_VIEW_X_MENU_ITEM_H

#include "include/core/SkImage.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace XOS::UI {

class Command;

/**
 * @brief A desktop menu entry with optional bitmap or SVG icon and arbitrary child depth.
 */
struct MenuItem {
    /**
     * @brief Displayed label. Empty labels are rendered as separators.
     */
    std::string text_;

    /**
     * @brief Shared bitmap icon used when no SVG was provided.
     */
    sk_sp<SkImage> icon_;

    /**
     * @brief Optional complete SVG icon source loaded by Skia.
     */
    std::string svg_icon_;

    /**
     * @brief Child entries displayed beside this row on hover or press.
     */
    std::vector<MenuItem> children_;

    /**
     * @brief Handler invoked after a leaf item closes the menu cascade.
     */
    std::function<void()> on_select_;

    /**
     * @brief Whether this row can be activated or expanded.
     */
    bool enabled_ = true;

    /**
     * @brief Whether the command represents a currently enabled option.
     */
    bool checked_ = false;

    /** Resolve the latest command state on menu open and re-check it at activation. */
    std::shared_ptr<Command> command_;
    // Optional metadata for a registered command. Keep the title independent of its hint.
    std::string command_name_, shortcut_, glyph_;
    [[nodiscard]] static MenuItem FromCommand(std::shared_ptr<Command> command);
};

}

#endif
