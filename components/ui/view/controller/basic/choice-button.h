/**
 * @file choice-button.h
 * @brief Handle keyboard traversal between peer choice controls.
 */

#ifndef XOS_UI_VIEW_CONTROLLER_BASIC_CHOICE_BUTTON_H
#define XOS_UI_VIEW_CONTROLLER_BASIC_CHOICE_BUTTON_H

#include "button.h"
#include "../../../backend/text-input-event.h"
#include "../../base/element-group.h"
#include "../../base/element-host.h"

namespace XOS::UI::Detail {

/**
 * @brief A segmented control and a tab strip each contribute one Tab stop. Arrow keys
 * change the selection without synthesizing a click on an unrelated sibling.
 */
class ChoiceButton : public Button {
public:

    /**
     * @brief Initialize the choice button.
     * @param index Zero-based position in the collection.
     * @param title User-visible title.
     */
    explicit ChoiceButton(std::size_t index, std::string_view title = {})
        : Button(title), index_(index) {
        SetTextEllipsis(true);
        SetDesktopTransition();
    }

    /**
     * @brief Move keyboard focus with the selected choice.
     * @param group Group.
     * @param index Zero-based position in the collection.
     */
    static void FollowSelection(const ElementGroup& group, std::size_t index) {
        const auto host = group.GetElementHost();
        if (!host || index >= group.GetChildren().size()) {
            return;
        }
        const auto old  = host->GetFocusedElement();
        const auto next = group.GetChildren()[index];
        if (!old || old == next || old->GetParent() != &group || !next->IsVisible() ||
            !next->GetStates().Has(ElementState::SELECTED)) {
            return;
        }
        const auto* choice = dynamic_cast<const ChoiceButton*>(old.get());
        if (choice && choice->HasPointerFocus()) {
            if (auto* target = dynamic_cast<ChoiceButton*>(next.get())) {
                target->RequestPointerFocus();
            }
        } else {
            next->RequestFocus();
        }
    }

protected:

    /**
     * @brief Select the item at a position in the control.
     * @param index Zero-based position in the collection.
     */
    virtual void Choose(std::size_t index) = 0;

    /**
     * @brief Check whether the control can receive keyboard focus.
     * @return True if the control is eligible for keyboard focus.
     */
    bool AcceptsFocus() const noexcept override {
        if (!Button::AcceptsFocus()) {
            return false;
        }
        if (GetStates().Has(ElementState::SELECTED)) {
            return true;
        }

        /*
         * If the selected item is unavailable, leave one route into the strip.
         * Tab alone must not change the application's selection.
         */
        const auto* group = dynamic_cast<ElementGroup*>(GetParent());
        if (!group) {
            return false;
        }
        bool first = false;
        for (const auto& item : group->GetChildren()) {
            if (!item->IsEnabled() || !item->IsVisible()) {
                continue;
            }
            if (item->GetStates().Has(ElementState::SELECTED)) {
                return false;
            }
            if (!first) {
                if (item.get() != this) {
                    return false;
                }
                first = true;
            }
        }
        return first;
    }

    /**
     * @brief Invoke the action associated with this choice.
     */
    void Activate() override {
        if (!DispatchClick() || !IsEnabled() || !IsVisible()) {
            return;
        }
        const auto host = GetElementHost();
        Choose(index_);

        /*
         * An inactive choice cannot take focus on pointer down. Respect any
         * focus or selection changes made by the application's callbacks.
         */
        if (host && !host->GetFocusedElement() && GetElementHost() == host &&
            GetStates().Has(ElementState::SELECTED)) {
            RequestPointerFocus();
        }
    }

    /**
     * @brief Route text editing commands from the native input system.
     * @param event Input or control event being dispatched.
     * @return True if the input was consumed.
     */
    bool OnTextInput(const TextInputEvent& event) override {
        if (event.type_ != TextInputEvent::Type::COMMAND || !IsEnabled()) {
            return Button::OnTextInput(event);
        }
        const auto* group = dynamic_cast<ElementGroup*>(GetParent());
        if (!group) {
            return false;
        }
        const auto items = group->GetChildren();
        if (index_ >= items.size()) {
            return false;
        }
        bool        forward;
        std::size_t at = index_;
        switch (event.command_) {
        case TextCommand::HOME:
            forward = true;
            at      = items.size() - 1;
            break;
        case TextCommand::END:
            forward = false;
            at      = 0;
            break;
        case TextCommand::LEFT:
        case TextCommand::RIGHT:
            forward =
                (event.command_ == TextCommand::RIGHT) != (GetWritingDirection() == YGDirectionRTL);
            break;
        default: return Button::OnTextInput(event);
        }
        for (std::size_t i = 0; i < items.size(); ++i) {
            at = forward ? (at + 1) % items.size() : (at ? at - 1 : items.size() - 1);
            if (items[at]->IsEnabled() && items[at]->IsVisible()) {
                if (at != index_) {
                    Choose(at);
                }
                break;
            }
        }
        return true;
    }

private:

    /**
     * @brief Zero-based position in the parent collection.
     */
    std::size_t index_;
};

}

#endif  // XOS_UI_VIEW_CONTROLLER_BASIC_CHOICE_BUTTON_H
