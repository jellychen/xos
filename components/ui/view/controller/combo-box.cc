/**
 * @file combo-box.cc
 * @brief Connects a styled selection trigger to an anchored virtual option list.
 */

#include "combo-box.h"

#include "../../attr/attributes.h"
#include "../container/list-view.h"
#include "../container/popup.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief Option row that uses the button's native pointer capture without stealing key focus.
 */
class ComboBoxRow final : public Button {
public:

    /**
     * @brief Allow the virtual list to define the complete row height.
     */
    ComboBoxRow() {
        EditLayout([](YGNodeRef node) {
            YGNodeStyleSetMinHeight(node, 0);
            YGNodeStyleSetPadding(node, YGEdgeVertical, 0);
        });
    }

    /**
     * @brief Apply option label and current palette to a realized row.
     * @param text Model caption.
     * @param ink Theme option text color.
     * @param fill Current row fill.
     */
    void Bind(std::string_view text, SkColor ink, SkColor fill) {
        SetText(text);
        SetTextColor(ink);
        SetButtonColor(fill);
    }

protected:

    /**
     * @brief Keep keyboard navigation on the trigger while a row is pressed.
     * @return False because rows are addressed by the trigger's highlight.
     */
    [[nodiscard]] bool AcceptsFocus() const noexcept override {
        return false;
    }
};

}

/**
 * @brief Initialize the standard popup indicator and trigger minimum size.
 */
ComboBox::ComboBox() {
    static_cast<void>(SetSvgIcon(R"svg(
        <svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" width="16" height="16">
            <path d="M4 6l4 4 4-4" fill="none" stroke="white" stroke-width="1.5"
                stroke-linecap="round" stroke-linejoin="round"/>
        </svg>)svg"));
    EditLayout([](YGNodeRef node) { YGNodeStyleSetMinWidth(node, 96); });
}

/**
 * @brief Parse the dropdown's model, selection and style attributes.
 * @param name Declarative property name.
 * @param value Input attribute token.
 * @return True for recognized valid input.
 */
bool ComboBox::SetAttribute(std::string_view name, std::string_view value) {
    if (name == "items") {
        std::vector<std::string> labels;
        if (!value.empty()) {
            for (;;) {
                const auto separator = value.find('|');
                labels.emplace_back(value.substr(0, separator));
                if (separator == std::string_view::npos) {
                    break;
                }
                value.remove_prefix(separator + 1);
            }
        }
        return SetItems(std::move(labels));
    }
    if (name == "selected-index") {
        if (value == "-1") {
            return SetSelectedIndex({});
        }
        if (value.empty()) {
            return false;
        }
        std::size_t index  = 0;
        const auto  result = std::from_chars(value.data(), value.data() + value.size(), index);
        return result.ec == std::errc{} && result.ptr == value.data() + value.size() &&
               SetSelectedIndex(index);
    }
    if (name == "placeholder") {
        placeholder_ = value;
        UpdateCaption();
        return true;
    }
    if (name == "popup-row-height") {
        const auto number = Detail::ParseNumber(value);
        return number && SetOptionRowHeight(*number);
    }
    if (name == "popup-width" || name == "popup-max-height") {
        const auto number = Detail::ParseNumber(value);
        return number && SetOptionsSize(
                             name == "popup-width" ? SkSize::Make(*number, popup_height_)
                                                   : SkSize::Make(popup_width_, *number));
    }
    if (name == "popup-background" || name == "popup-text-color" || name == "popup-highlight") {
        const auto color = Detail::ParseColor(value);
        if (!color) {
            return false;
        }
        CloseOptions();
        auto& target = name == "popup-background"   ? popup_background_
                       : name == "popup-text-color" ? popup_text_
                                                    : popup_highlight_;
        target       = *color;
        return true;
    }
    if (name == "enabled") {
        if (const auto enabled = Detail::ParseBoolean(value)) {
            SetEnabled(*enabled);
            return true;
        }
        return false;
    }
    return Button::SetAttribute(name, value);
}

/**
 * @brief Replace the model and keep only a valid committed index.
 * @param items New labels in model order.
 * @return True when the virtual index range accepted the model.
 */
bool ComboBox::SetItems(std::vector<std::string> items) {
    if (items.size() > static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max())) {
        return false;
    }
    CloseOptions();
    items_ = std::move(items);
    if (selected_ && *selected_ >= items_.size()) {
        return SetSelectedIndex({});
    }
    UpdateCaption();
    return true;
}

/**
 * @brief Disable input before dismissing the option list.
 * @param enabled True to accept a new interaction.
 */
void ComboBox::SetEnabled(bool enabled) {
    const auto keepAlive = weak_from_this().lock();
    Button::SetEnabled(enabled);
    if (!IsEnabled()) {
        CloseOptions();
    }
}

/**
 * @brief Get the committed index independently of the keyboard highlight.
 * @return Current selection or no value.
 */
std::optional<std::size_t> ComboBox::GetSelectedIndex() const noexcept {
    return selected_;
}

/**
 * @brief Store the selection before notifying listeners and delegated receivers.
 * @param index New index, or no value to clear it.
 * @return True when the model contains the index or it is empty.
 */
bool ComboBox::SetSelectedIndex(std::optional<std::size_t> index) {
    if (index && *index >= items_.size()) {
        return false;
    }
    if (selected_ != index) {
        selected_ = index;
        UpdateCaption();
        if (auto list = list_.lock(); index && list && IsOpen()) {
            Highlight(*list, *index);
        }
        if (auto callback = selection_changed_;
            EmitEvent("selection-changed", index ? std::to_string(*index) : "-1") && callback) {
            (*callback)(index);
        }
    }
    return true;
}

/**
 * @brief Register the typed selection receiver.
 * @param handler Receiver owned by the control, or empty to clear.
 */
void ComboBox::SetOnSelectionChanged(SelectionHandler handler) {
    selection_changed_ = handler ? std::make_shared<SelectionHandler>(std::move(handler)) : nullptr;
}

/**
 * @brief Apply overlay dimensions without replacing the active list.
 * @param size Preferred width and maximum height before viewport clipping.
 * @return True for valid dimensions.
 */
bool ComboBox::SetOptionsSize(SkSize size) {
    if (!std::isfinite(size.width()) || size.width() < 0 || !std::isfinite(size.height()) ||
        size.height() < 1 || size.height() > 32767) {
        return false;
    }
    popup_width_  = size.width();
    popup_height_ = size.height();
    if (IsOpen()) {
        static_cast<void>(Popup::Resize(*this, GetOptionsExtent()));
    }
    return true;
}

/**
 * @brief Resize the realized rows and keep the highlighted option in the visible window.
 * @param height Requested row height in logical pixels.
 * @return True for a supported row height.
 */
bool ComboBox::SetOptionRowHeight(float height) {
    if (!std::isfinite(height) || height < 1 || height > 32767) {
        return false;
    }
    if (height != row_height_) {
        row_height_ = height;
        if (const auto list = list_.lock(); list && IsOpen()) {
            static_cast<void>(list->SetRowHeight(height));
            static_cast<void>(Popup::Resize(*this, GetOptionsExtent()));
            list->ScrollToIndex(highlighted_);
        }
    }
    return true;
}

/**
 * @brief Use the smaller of the content height and the requested maximum height.
 * @return Logical dimensions passed to the popup host.
 */
SkSize ComboBox::GetOptionsExtent() const noexcept {
    return SkSize::Make(
        popup_width_, std::min(popup_height_, row_height_ * static_cast<float>(items_.size())));
}

/**
 * @brief Attach a virtual list with a binder scoped to this popup instance.
 * @return True when the list is open.
 */
bool ComboBox::OpenOptions() {
    if (IsOpen()) {
        return true;
    }
    if (!IsEnabled() || items_.empty()) {
        return false;
    }
    auto list = std::make_shared<ListView>();
    list->SetBackground(popup_background_);
    static_cast<void>(list->SetRowHeight(row_height_));
    highlighted_      = selected_.value_or(0);
    const auto owner  = weak_from_this();
    const auto source = std::weak_ptr(list);
    if (!list->SetItems(
            items_.size(),
            [] { return std::make_shared<ComboBoxRow>(); },
            [owner, source](Element& view, std::size_t index) {
                const auto combo = std::static_pointer_cast<ComboBox>(owner.lock());
                if (!combo || index >= combo->items_.size()) {
                    return;
                }
                auto& row = static_cast<ComboBoxRow&>(view);
                row.Bind(
                    combo->items_[index],
                    combo->popup_text_,
                    index == combo->highlighted_ ? combo->popup_highlight_
                                                 : combo->popup_background_);
                row.SetOnClick([owner, source, index] {
                    const auto popup = source.lock();
                    if (auto control = owner.lock(); control && popup) {
                        static_cast<ComboBox&>(*control).Choose(*popup, index);
                    }
                });
            })) {
        return false;
    }
    if (!Popup::OpenToolWindow(*this, list, GetOptionsExtent())) {
        return false;
    }
    list_ = list;
    list->ScrollToIndex(highlighted_);
    static_cast<void>(RequestFocus());
    return IsOpen();
}

/**
 * @brief Dismiss this control's popup and invalidate its weak row source.
 */
void ComboBox::CloseOptions() {
    list_.reset();
    Popup::Close(*this);
}

/**
 * @brief Check whether an option list is attached to this trigger.
 * @return True while both the host and control agree on ownership.
 */
bool ComboBox::IsOpen() const noexcept {
    return !list_.expired() && Popup::IsOpen(*this);
}

/**
 * @brief Toggle the list only after a permitted click.
 */
void ComboBox::Activate() {
    if (DispatchClick()) {
        if (IsOpen()) {
            CloseOptions();
        } else {
            static_cast<void>(OpenOptions());
        }
    }
}

/**
 * @brief Open from the arrow keys, browse without committing and confirm on activation.
 * @param event Portable keyboard or editing input.
 * @return True if the control processed the command.
 */
bool ComboBox::OnTextInput(const TextInputEvent& event) {
    if (!IsEnabled() || event.type_ != TextInputEvent::Type::COMMAND) {
        return Button::OnTextInput(event);
    }
    if (auto list = list_.lock(); list && IsOpen()) {
        switch (event.command_) {
        case TextCommand::UP:
            Highlight(*list, highlighted_ == 0 ? 0 : highlighted_ - 1);
            return true;
        case TextCommand::DOWN:
            Highlight(*list, std::min(highlighted_ + 1, items_.size() - 1));
            return true;
        case TextCommand::HOME:     Highlight(*list, 0); return true;
        case TextCommand::END:      Highlight(*list, items_.size() - 1); return true;
        case TextCommand::ACTIVATE:
        case TextCommand::ENTER:    Choose(*list, highlighted_); return true;
        default:                    break;
        }
    } else if (event.command_ == TextCommand::UP || event.command_ == TextCommand::DOWN) {
        return OpenOptions();
    }
    return Button::OnTextInput(event);
}

/**
 * @brief Keep the popup within the trigger's current focus session.
 * @param focused New logical keyboard focus state.
 */
void ComboBox::OnFocusChanged(bool focused) {
    Button::OnFocusChanged(focused);
    if (!focused) {
        CloseOptions();
    }
}

/**
 * @brief Reflect the committed choice in the trigger caption.
 */
void ComboBox::UpdateCaption() {
    SetText(selected_ ? items_[*selected_] : placeholder_);
}

/**
 * @brief Refresh the highlighted row pair and reveal the new row.
 * @param list Current virtual list.
 * @param index New highlighted index.
 */
void ComboBox::Highlight(ListView& list, std::size_t index) {
    const auto previous = std::exchange(highlighted_, index);
    if (index != previous) {
        list.RefreshItem(previous);
        list.RefreshItem(index);
    }
    const auto top            = static_cast<double>(row_height_) * index;
    const auto offset         = list.GetScrollOffset();
    const auto viewportHeight = list.GetBounds().height();
    if (top < offset || viewportHeight < row_height_) {
        list.ScrollTo(top);
    } else if (top + row_height_ > offset + viewportHeight) {
        list.ScrollTo(top + row_height_ - viewportHeight);
    }
}

/**
 * @brief Discard stale row callbacks and commit the current list's selection.
 * @param list List which emitted the input.
 * @param index Chosen item index.
 */
void ComboBox::Choose(const ListView& list, std::size_t index) {
    if (IsEnabled() && list_.lock().get() == &list && IsOpen() && index < items_.size()) {
        CloseOptions();
        SetSelectedIndex(index);
    }
}

}
