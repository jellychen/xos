/**
 * @file console-input.cc
 * @brief Preserves native text editing while routing console shortcuts.
 */

#include "console-input.h"

#include <utility>

namespace XOS::UI::Detail {

/**
 * @brief Connect or clear the enclosing console's command shortcuts.
 * @param handler New shortcut recipient, or empty to disconnect.
 */
void ConsoleInput::SetShortcutHandler(std::function<bool(TextCommand)> handler) {
    on_shortcut_ = std::move(handler);
}

/**
 * @brief Connect the viewport callback used before processing terminal input.
 * @param handler Borrowed viewport operation owned until disconnected.
 */
void ConsoleInput::SetBeforeEdit(std::function<void()> handler) {
    before_edit_ = std::move(handler);
}

/**
 * @brief Submit or recall commands when native composition has finished.
 * @param event Portable text input or command.
 * @return True if the event was handled.
 */
bool ConsoleInput::OnTextInput(const TextInputEvent& event) {
    if (before_edit_ && event.type_ != TextInputEvent::Type::UNMARK) {
        before_edit_();
    }
    if (event.type_ == TextInputEvent::Type::COMMAND) {
        const auto command = event.command_;
        if (HasMarkedText()) {
            if (command == TextCommand::ENTER) {
                TextInputEvent confirm;
                confirm.type_ = TextInputEvent::Type::CONFIRM_MARKED;
                return TextField::OnTextInput(confirm);
            }
        } else if (
            on_shortcut_ &&
            (command == TextCommand::ENTER ||
             (!event.extend_ && (command == TextCommand::UP || command == TextCommand::DOWN)))) {
            /*
             * Command delivery can release the console and disconnect this callback.
             */
            const auto handler = on_shortcut_;
            return handler(command);
        }
    }
    return TextField::OnTextInput(event);
}

}
