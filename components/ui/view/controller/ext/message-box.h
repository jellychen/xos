/**
 * @file message-box.h
 * @brief Displays alerts and confirmation dialogs with asynchronous results.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_ADVANCED_MESSAGE_BOX_H
#define NXR_UI_VIEW_CONTROLLER_ADVANCED_MESSAGE_BOX_H

#include "message-box-options.h"

#include <functional>

namespace XOS::UI {

class Application;

/**
 * @brief Shows a standard message and one or more actions using themed Skia views.
 */
class MessageBox final {
public:

    /**
     * @brief Receives the chosen button index after closing, or no value for dismissal.
     */
    using Completion = std::function<void(std::optional<std::size_t>)>;

    /**
     * @brief Open an alert or confirmation dialog without entering a nested event loop.
     * @param app Application which owns the parent window.
     * @param options Message text, buttons, theme and modal owner.
     * @param completed Optional callback run after the dialog closes and restores owner input.
     * @return Native dialog window, or null for invalid options or an unavailable owner.
     */
    [[nodiscard]] static std::shared_ptr<Window> Show(
        Application& app,
        const MessageBoxOptions& options,
        Completion completed = {});
};

}

#endif
