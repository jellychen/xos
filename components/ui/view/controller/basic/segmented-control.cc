#include "segmented-control.h"

#include "choice-button.h"
#include "choice-items.h"
#include "view/attr/attributes.h"

#include <algorithm>
#include <charconv>
#include <utility>

namespace XOS::UI {

class SegmentedControl::Segment final : public Detail::ChoiceButton {
public:

    Segment(std::string_view title, std::size_t index) : ChoiceButton(index, title) {
        SetAttribute("flex-grow", "1");
        SetAttribute("flex-basis", "0");
        SetAttribute("min-width", "0");
        SetAttribute("padding-vertical", "2");
        SetAttribute("padding-horizontal", "5");
        SetAttribute("font-weight", "500");
        SetFontSize(13);
        SetCornerRadius(7);
    }

    void Apply(bool active, SkColor accent, SkColor ink, SkColor muted) {
        SetVisualState(ElementState::SELECTED, active);
        SetBorderless(!active);
        SetButtonColor(active ? accent : SK_ColorTRANSPARENT);
        SetRelief(active);
        SetAttribute("focus-ring-color", active ? "#BAFFFFFF" : "#387AFF");
        SetTextColor(ink);
        SetDisabledInk(active ? muted : SkColorSetA(muted, SkColorGetA(muted) * 2 / 3));
    }

protected:

    AccessibilityRole GetAccessibilityRole() const noexcept override {
        return AccessibilityRole::RADIO_BUTTON;
    }

    void DescribeAccessibility(AccessibilityNode& node) const override {
        Button::DescribeAccessibility(node);
        node.value_ = GetStates().Has(ElementState::SELECTED);
    }

    void Choose(std::size_t index) override {
        if (auto* owner = dynamic_cast<SegmentedControl*>(GetParent())) {
            owner->SetSelectedIndex(index);
        }
    }
};

SegmentedControl::SegmentedControl() {
    SetAttribute("flex-direction", "row");
    SetAttribute("gap", "2");
    SetAttribute("padding", "3");
    SetAttribute("min-height", "34");
    SetBackground(0xFFE9ECF2);
    SetCornerRadius(10);
}

bool SegmentedControl::SetAttribute(std::string_view name, std::string_view value) {
    if (name == "items") {
        return Detail::ApplyChoiceItems(*this, value);
    }
    if (name == "selected-index") {
        if (value.empty()) {
            return false;
        }
        std::size_t index  = 0;
        const auto  end    = value.data() + value.size();
        const auto  parsed = std::from_chars(value.data(), end, index);
        return parsed.ec == std::errc{} && parsed.ptr == end && SetSelectedIndex(index);
    }
    auto* field = name == "selected-color"        ? &accent_
                  : name == "text-color"          ? &ink_
                  : name == "selected-text-color" ? &selected_ink_
                                                  : nullptr;
    if (!field) {
        return ElementGroup::SetAttribute(name, value);
    }
    const auto color = Detail::ParseColor(value);
    if (!color) {
        return false;
    }
    if (std::exchange(*field, *color) != *color) {
        for (std::size_t i = 0; i < items_.size(); ++i) {
            Refresh(i);
        }
    }
    return true;
}

bool SegmentedControl::SetItems(std::vector<std::string> items) {
    if (items == items_) {
        return true;
    }
    if (std::ranges::any_of(items, &std::string::empty)) {
        return false;
    }
    items_ = std::move(items);
    if (items_.empty()) {
        selected_.reset();
    } else if (!selected_ || *selected_ >= items_.size()) {
        selected_ = 0;
    }
    while (GetChildren().size() > items_.size()) {
        static_cast<void>(RemoveChild(*GetChildren().back()));
    }
    for (std::size_t i = 0; i < items_.size(); ++i) {
        if (i == GetChildren().size()) {
            AddChild(std::make_shared<Segment>(items_[i], i));
        } else if (auto* segment = dynamic_cast<Segment*>(GetChildren()[i].get())) {
            segment->SetText(items_[i]);
        }
        Refresh(i);
    }
    return true;
}

void SegmentedControl::Refresh(std::size_t index) {
    if (index >= GetChildren().size()) {
        return;
    }
    if (auto* child = dynamic_cast<Segment*>(GetChildren()[index].get())) {
        child->Apply(index == selected_, accent_, index == selected_ ? selected_ink_ : ink_, ink_);
    }
}

bool SegmentedControl::SetSelectedIndex(std::size_t index) {
    if (index >= items_.size() || index >= GetChildren().size()) {
        return false;
    }
    if (index == selected_) {
        return true;
    }
    const auto previous = std::exchange(selected_, index);
    if (previous) {
        Refresh(*previous);
    }
    Refresh(index);
    const auto handler = changed_;
    const auto weak = weak_from_this();
    const bool notify = !HasEventSubscriber("selection-changed") ||
                        EmitEvent("selection-changed", std::to_string(index));
    if (notify && handler) (*handler)(index);
    if (const auto group = weak.lock()) {
        Detail::ChoiceButton::FollowSelection(static_cast<const ElementGroup&>(*group), index);
    }
    return true;
}

void SegmentedControl::SetOnSelectionChanged(std::function<void(std::size_t)> callback) {
    changed_ = callback ? std::make_shared<decltype(callback)>(std::move(callback)) : nullptr;
}

}
