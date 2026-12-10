/**
 * @file message-box-options.h
 * @brief Sets message-box text, actions and appearance.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_ADVANCED_MESSAGE_BOX_OPTIONS_H
#define NXR_UI_VIEW_CONTROLLER_ADVANCED_MESSAGE_BOX_OPTIONS_H

#include "platform/window-options.h"

#include <cstddef>
#include <optional>
#include <vector>

namespace XOS::UI {

class Theme;

/**
 * @brief Describes an alert or confirmation dialog displayed inside a native modal window.
 */
struct MessageBoxOptions {
    /**
     * @brief Compact default window dimensions, caption and required modal owner.
     */
    WindowOptions window_{.title_ = "Message", .width_ = 364, .height_ = 112,
                          .min_width_ = 280, .min_height_ = 100};

    /**
     * @brief Plain UTF-8 body text, which folds to the available width and can scroll.
     */
    std::string message_;

    /**
     * @brief Nonempty button captions, displayed in insertion order.
     */
    std::vector<std::string> buttons_{"OK"};

    /**
     * @brief Initially focused button index.
     */
    std::size_t default_button_ = 0;

    /**
     * @brief Result chosen by Escape, or no value to dismiss without choosing a button.
     */
    std::optional<std::size_t> cancel_button_;

    /**
     * @brief Optional theme borrowed until the dialog's content has been built.
     */
    const Theme* theme_ = nullptr;
};

}

#endif
