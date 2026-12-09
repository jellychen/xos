/**
 * @file spin-box-editor.h
 * @brief Adapts native text editing to a numeric stepper's commit policy.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_BASIC_SPIN_BOX_EDITOR_H
#define NXR_UI_VIEW_CONTROLLER_BASIC_SPIN_BOX_EDITOR_H

#include "text-field.h"

namespace XOS::UI {

class SpinBox;

namespace Detail {

/**
 * @brief Reuses native IME, selection and clipboard behavior in a spin box.
 */
class SpinBoxEditor final : public TextField {
public:

    /**
     * @brief Create the stepper's single-line input view.
     * @param owner Borrowed composite owner, which clears the reference before destruction.
     */
    explicit SpinBoxEditor(SpinBox& owner);

    /**
     * @brief Detach editing commands from a composite that is being destroyed.
     */
    void ClearOwner() noexcept;

private:

    /**
     * @brief Intercept step, submit and revert commands while retaining ordinary editor behavior.
     * @param event Portable text event or command.
     * @return True if the editor handled the event.
     */
    bool OnTextInput(const TextInputEvent& event) override;

    /**
     * @brief Commit the draft when focus leaves the editor.
     * @param focused New editor focus state.
     */
    void OnFocusChanged(bool focused) override;

    /**
     * @brief Borrowed stepper owner, cleared before the parent releases its editor.
     */
    SpinBox* owner_;
};

}
}

#endif
