/**
 * @file console-input.h
 * @brief Connects native text editing to console command navigation.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_CONSOLE_INPUT_H
#define NXR_UI_VIEW_CONTROLLER_CONSOLE_INPUT_H

#include "text-field.h"

namespace XOS::UI::Detail {

/**
 * @brief A single-line editor with a console's Enter and history shortcuts.
 */
class ConsoleInput final : public TextField {
public:

    /**
     * @brief Install or disconnect the enclosing console's shortcut handler.
     * @param handler Callback returning whether it consumed the command.
     */
    void SetShortcutHandler(std::function<bool(TextCommand)> handler);

protected:

    /**
     * @brief Route console shortcuts around composition and native editing.
     * @param event Normalized input from the active desktop backend.
     * @return True when the editor or console consumed the event.
     */
    bool OnTextInput(const TextInputEvent& event) override;

private:

    /**
     * @brief Shortcut handler, disconnected when the enclosing console is destroyed.
     */
    std::function<bool(TextCommand)> on_shortcut_;
};

}

#endif
