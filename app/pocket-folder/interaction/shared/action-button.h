/**
 * @file action-button.h
 * @brief Preserve keyboard focus cues without painting a ring on mouse clicks.
 */

#ifndef APP_POCKET_FOLDER_INTERACTION_SHARED_ACTION_BUTTON_H
#define APP_POCKET_FOLDER_INTERACTION_SHARED_ACTION_BUTTON_H

#include <components/ui/platform/pointer-event.h>
#include <components/ui/platform/text-input-event.h>
#include <components/ui/view/controller/basic/button.h>

namespace XOS::PocketFolder {

/**
 * @brief Pointer activation uses hover and press feedback. Keyboard and accessibility
 *        navigation still use the standard button focus and activation policies.
 */
class ActionButton final : public UI::Button {
public:

    using UI::Button::Button;

private:

    /**
     * @brief Hide the keyboard cue during mouse selection while retaining key routing.
     * @param event Input in button coordinates.
     * @return Whether the button consumed the gesture.
     */
    bool OnPointer(const UI::PointerEvent& event) override {
        if (event.type_ == UI::PointerEvent::Type::DOWN) {
            SetPointerMode(true);
        }
        return UI::Button::OnPointer(event);
    }

    /**
     * @brief Reset the cue before the next keyboard or accessibility focus request.
     * @param focused Current focus.
     */
    void OnFocusChanged(bool focused) override {
        if (!focused) {
            SetPointerMode(false);
        }
        UI::Button::OnFocusChanged(focused);
    }

    /**
     * @brief Restore keyboard cues as soon as command navigation resumes.
     * @param event Key command.
     * @return Whether the built-in action handled the event.
     */
    bool OnTextInput(const UI::TextInputEvent& event) override {
        if (event.type_ == UI::TextInputEvent::Type::COMMAND) {
            SetPointerMode(false);
        }
        return UI::Button::OnTextInput(event);
    }

    /**
     * @brief Use the same one-pixel cue for commands and row actions.
     * @param pointer Whether a pointer initiated selection.
     */
    void SetPointerMode(bool pointer) {
        if (pointer_ != pointer) {
            pointer_ = pointer;
            SetAttribute("focus-ring-width", pointer ? "0" : "1");
        }
    }

    bool pointer_ = false;
};

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_INTERACTION_SHARED_ACTION_BUTTON_H
