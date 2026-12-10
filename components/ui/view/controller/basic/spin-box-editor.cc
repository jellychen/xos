/**
 * @file spin-box-editor.cc
 * @brief Connects numeric step, commit and cancel actions to the portable text editor.
 */

#include "spin-box-editor.h"

#include "spin-box.h"

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Declarative property names.
 */
constexpr char kOutlineWidthAttribute[] = "outline-width";

/**
 * @brief Default values and palette entries.
 */
constexpr char kDefaultOutlineWidth[] = "0";

}

/**
 * @brief Remember the composite while it owns numeric editing.
 * @param owner Borrowed spin box.
 */
SpinBoxEditor::SpinBoxEditor(SpinBox& owner) : owner_(&owner) {
    SetBackground(SK_ColorTRANSPARENT);
    SetAttribute(kOutlineWidthAttribute, kDefaultOutlineWidth);
}

/**
 * @brief Release the owner's borrowed reference for externally retained editors.
 */
void SpinBoxEditor::ClearOwner() noexcept {
    owner_ = nullptr;
}

/**
 * @brief Process numeric commands once an input method has finished composing text.
 * @param event Portable input method or keyboard event.
 * @return True when handled by either the spin box or the editor.
 */
bool SpinBoxEditor::OnTextInput(const TextInputEvent& event) {
    if (owner_ && event.type_ == TextInputEvent::Type::COMMAND && !HasMarkedText()) {
        if (event.command_ == TextCommand::UP || event.command_ == TextCommand::DOWN) {
            owner_->Step(event.command_ == TextCommand::UP ? 1 : -1);
            return true;
        }
        if (event.command_ == TextCommand::ESCAPE) {
            owner_->RefreshEditor();
            return true;
        }
        if (event.command_ == TextCommand::ENTER) {
            owner_->CommitEditor();
            return true;
        }
    }
    return TextField::OnTextInput(event);
}

/**
 * @brief Finish or discard the numeric draft after the standard focus transition.
 * @param focused True while the text field has keyboard focus.
 */
void SpinBoxEditor::OnFocusChanged(bool focused) {
    TextField::OnFocusChanged(focused);
    if (owner_) {
        owner_->editor_focused_ = focused;
        owner_->Invalidate();
        if (!focused) {
            owner_->CommitEditor();
        }
    }
}

}
