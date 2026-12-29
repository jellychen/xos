/**
 * @file combo-box.cc
 * @brief Connects a styled selection trigger to an anchored virtual option list.
 */

#include "combo-box.h"
#include "../../../renderer/control-relief.h"

#include "../../attr/attributes.h"
#include "../../../renderer/control-glyph.h"
#include "../../base/element-group.h"
#include "../container/list-view.h"
#include "../../x/popup.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief Declarative property names.
 */
constexpr char kIconPositionAttribute[]     = "icon-position";
constexpr char kItemsAttribute[]            = "items";
constexpr char kSelectedIndexAttribute[]    = "selected-index";
constexpr char kPlaceholderAttribute[]      = "placeholder";
constexpr char kPopupRowHeightAttribute[]   = "popup-row-height";
constexpr char kPopupGapAttribute[]         = "popup-gap";
constexpr char kPopupAnimationAttribute[]   = "popup-animation";
constexpr char kPopupWidthAttribute[]       = "popup-width";
constexpr char kPopupMaxHeightAttribute[]   = "popup-max-height";
constexpr char kIndicatorColorAttribute[]   = "indicator-color";
constexpr char kSvgIconAttribute[]          = "svg-icon";
constexpr char kSvgIconSrcAttribute[]       = "svg-icon-src";
constexpr char kIconSrcAttribute[]          = "icon-src";
constexpr char kPopupBackgroundAttribute[]  = "popup-background";
constexpr char kPopupTextColorAttribute[]   = "popup-text-color";
constexpr char kPopupHighlightAttribute[]   = "popup-highlight";
constexpr char kPopupBorderColorAttribute[] = "popup-border-color";
constexpr char kPopupHoverColorAttribute[]  = "popup-hover-color";
constexpr char kPopupCheckColorAttribute[]  = "popup-check-color";
constexpr char kEnabledAttribute[]          = "enabled";
constexpr char kMinHeightAttribute[]        = "min-height";
constexpr char kFlexGrowAttribute[]         = "flex-grow";
constexpr char kScrollbarAttribute[]        = "scrollbar";

/**
 * @brief Text, formats and tokens used by this implementation.
 */
constexpr char kTrailing[] = "trailing";
constexpr char kHidden[]   = "false";

/**
 * @brief Event names used to route actions through the view tree.
 */
constexpr char k1Event[]                = "-1";
constexpr char kSelectionChangedEvent[] = "selection-changed";

/**
 * @brief Default values and palette entries.
 */
constexpr char kDefaultMinHeight[] = "0";
constexpr char kDefaultFlexGrow[]  = "1";

/**
 * @brief Padding around the option list inside the rounded popup.
 */
constexpr float kPopupInset = 4;

/**
 * @brief Space reserved for the committed selection check.
 */
constexpr float kCheckSlot = 15;

/**
 * @brief Option row that uses the button's native pointer capture without stealing key focus.
 */
class ComboBoxRow final : public Button {
public:

    /**
     * @brief Allow the virtual list to size the row and configure hover timing.
     * @param animate True to ease hover on a native display clock.
     */
    explicit ComboBoxRow(bool animate) {
        SetTextEllipsis(true);
        EditLayout([](YGNodeRef node) {
            YGNodeStyleSetMinHeight(node, 0);
            YGNodeStyleSetPadding(node, YGEdgeVertical, 0);
        });
        SetCornerRadius(6);

        /*
         * Drive the artwork weights without filling the full hit rectangle.
         */
        SetStateStyle(ElementState::HOVER, {.background_ = SK_ColorTRANSPARENT});
        SetStateStyle(ElementState::PRESSED, {.background_ = SK_ColorTRANSPARENT});
        if (animate) {
            SetStateTransition(std::chrono::milliseconds(75), Easing::EaseOut());
        }
    }

    /**
     * @brief Apply caption, current selection and keyboard highlight to a recycled row.
     * @param text Option caption.
     * @param ink Option text color.
     * @param hover Mouse hover fill.
     * @param highlight Keyboard highlight fill.
     * @param check Selected option's mark color.
     * @param selected Whether this option is committed.
     * @param active Whether this option is highlighted from the keyboard.
     */
    void Bind(
        std::string_view text,
        SkColor          ink,
        SkColor          hover,
        SkColor          highlight,
        SkColor          check,
        bool             selected,
        bool             active) {
        SetText(text);
        SetTextColor(ink);
        hover_           = hover;
        highlight_color_ = highlight;
        check_color_     = check;
        selected_        = selected;
        active_          = active;
        Invalidate();
    }

protected:

    /**
     * @brief Paint distinct selection, keyboard and mouse feedback inside the row.
     * @param canvas Local drawing destination.
     * @param bounds Row bounds including its click area.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override {
        const bool  rtl   = GetWritingDirection() == YGDirectionRTL;
        const float hover = GetStateWeight(ElementState::HOVER);
        if (active_) {
            Detail::DrawMenuHighlight(canvas, bounds, highlight_color_, 1);
        }
        Detail::DrawMenuHighlight(canvas, bounds, hover_, IsArmed() ? 1.f : hover);
        Detail::DrawMenuHighlight(
            canvas, bounds, SkColorSetA(check_color_, 44), GetStateWeight(ElementState::PRESSED));
        if (selected_) {
            const float x = rtl ? bounds.right() - 10 : bounds.left() + 10;
            Detail::DrawControlCheck(canvas, {x, bounds.centerY()}, check_color_);
        }
        auto caption = bounds.makeInset(6, 0);
        if (rtl) {
            caption.fRight -= kCheckSlot;
        } else {
            caption.fLeft += kCheckSlot;
        }
        if (!caption.isEmpty()) {
            SkAutoCanvasRestore restore(&canvas, true);
            canvas.clipRect(caption);
            DrawText(canvas, caption, false);
        }
    }

    /**
     * @brief Keep keyboard navigation on the trigger while a row is pressed.
     * @return False because rows are addressed by the trigger's highlight.
     */
    [[nodiscard]] bool AcceptsFocus() const noexcept override {
        return false;
    }

private:

    /**
     * @brief Last installed hover fill.
     */
    SkColor hover_ = SK_ColorTRANSPARENT;

    /**
     * @brief Color of the option reached from the keyboard.
     */
    SkColor highlight_color_ = SK_ColorTRANSPARENT;

    /**
     * @brief Color of the committed selection checkmark.
     */
    SkColor check_color_ = SK_ColorBLACK;

    /**
     * @brief The currently committed option.
     */
    bool selected_ = false;

    /**
     * @brief The pending keyboard option.
     */
    bool active_ = false;
};

}

/**
 * @brief Initialize the standard popup indicator and trigger minimum size.
 */
ComboBox::ComboBox() {
    SetTextEllipsis(true);
    Button::SetAttribute(kIconPositionAttribute, kTrailing);
    EditLayout([](YGNodeRef node) {
        YGNodeStyleSetMinWidth(node, 96);
        YGNodeStyleSetPadding(node, YGEdgeEnd, 23);
    });
}

/**
 * @brief Parse the dropdown's model, selection and style attributes.
 * @param name Declarative property name.
 * @param value Input attribute token.
 * @return True for recognized valid input.
 */
bool ComboBox::SetAttribute(std::string_view name, std::string_view value) {
    if (name == kItemsAttribute) {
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
    if (name == kSelectedIndexAttribute) {
        if (value == k1Event) {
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
    if (name == kPlaceholderAttribute) {
        placeholder_ = value;
        UpdateCaption();
        return true;
    }
    if (name == kPopupRowHeightAttribute) {
        const auto number = Detail::ParseNumber(value);
        return number && SetOptionRowHeight(*number);
    }
    if (name == kPopupGapAttribute) {
        const auto gap = Detail::ParseNumber(value);
        return gap && SetOptionsGap(*gap);
    }
    if (name == kPopupAnimationAttribute) {
        if (const auto enabled = Detail::ParseBoolean(value)) {
            SetPopupAnimationEnabled(*enabled);
            return true;
        }
        return false;
    }
    if (name == kPopupWidthAttribute || name == kPopupMaxHeightAttribute) {
        const auto number = Detail::ParseNumber(value);
        return number && SetOptionsSize(
                             name == kPopupWidthAttribute ? SkSize::Make(*number, popup_height_)
                                                          : SkSize::Make(popup_width_, *number));
    }
    if (name == kIndicatorColorAttribute) {
        if (const auto color = Detail::ParseColor(value)) {
            indicator_ = *color;
            Invalidate();
            return true;
        }
        return false;
    }
    if (name == "icon" || name == kSvgIconAttribute || name == kSvgIconSrcAttribute ||
        name == kIconSrcAttribute) {
        if (!Button::SetAttribute(name, value)) {
            return false;
        }
        custom_icon_ = name != "icon" || value != "none";
        return true;
    }
    constexpr std::pair<std::string_view, SkColor ComboBox::*> kPopupColors[]{
        { kPopupBackgroundAttribute, &ComboBox::popup_background_},
        {  kPopupTextColorAttribute,       &ComboBox::popup_text_},
        {  kPopupHighlightAttribute,  &ComboBox::popup_highlight_},
        {kPopupBorderColorAttribute,     &ComboBox::popup_border_},
        { kPopupHoverColorAttribute,      &ComboBox::popup_hover_},
        { kPopupCheckColorAttribute,      &ComboBox::popup_check_},
    };
    for (const auto& [key, target] : kPopupColors) {
        if (name == key) {
            const auto color = Detail::ParseColor(value);
            if (!color) {
                return false;
            }
            if (this->*target != *color) {
                CloseOptions();
                this->*target = *color;
            }
            return true;
        }
    }
    if (name == kEnabledAttribute) {
        if (const auto enabled = Detail::ParseBoolean(value)) {
            SetEnabled(*enabled);
            return true;
        }
        return false;
    }
    return Button::SetAttribute(name, value);
}

/**
 * @brief Repaint only realized options when the trigger's logical font size changes.
 * @param size Positive finite logical size.
 * @return True when accepted by the trigger.
 */
bool ComboBox::SetFontSize(float size) {
    const auto previous = GetFontSize();
    if (!Button::SetFontSize(size)) {
        return false;
    }
    if (const auto list = list_.lock(); list && previous != size && IsOpen()) {
        static_cast<void>(list->RefreshItems(0, items_.size()));
    }
    return true;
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

    /*
     * Rebinding the current model must not interrupt a keyboard preview.
     */
    if (items_ == items) {
        return true;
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
        const auto previous = std::exchange(selected_, index);
        UpdateCaption();
        if (auto list = list_.lock(); list && IsOpen()) {
            const auto active = highlighted_;
            if (index) {
                Highlight(*list, *index);
                if (*index == active) {
                    list->RefreshItem(*index);
                }
            }

            /*
             * Highlight already rebound the old active row when it moved to a new selection.
             */
            if (previous && (!index || *previous != active)) {
                list->RefreshItem(*previous);
            }
        }
        if (auto callback = selection_changed_;
            EmitEvent(kSelectionChangedEvent, index ? std::to_string(*index) : k1Event) &&
            callback) {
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
        popup_width_,
        std::min(popup_height_, row_height_ * static_cast<float>(items_.size()) + 2 * kPopupInset));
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
    auto panel = std::make_shared<ElementGroup>();
    panel->SetBackground(popup_background_);
    panel->SetCornerRadius(10);
    panel->SetPhysicalBorder(1, popup_border_);
    panel->SetClipToOutline(true);
    panel->EditLayout([](YGNodeRef node) { YGNodeStyleSetPadding(node, YGEdgeAll, kPopupInset); });
    auto list = std::make_shared<ListView>();
    list->SetAttribute(kMinHeightAttribute, kDefaultMinHeight);
    list->SetAttribute(kFlexGrowAttribute, kDefaultFlexGrow);
    list->SetAttribute(kScrollbarAttribute, kHidden);
    static_cast<void>(list->SetRowHeight(row_height_));
    highlighted_       = selected_.value_or(0);
    const auto owner   = weak_from_this();
    const auto source  = std::weak_ptr(list);
    const bool animate = popup_animation_enabled_ && !GetWindowAppearance().reduced_motion_;
    if (!list->SetItems(
            items_.size(),
            [animate] { return std::make_shared<ComboBoxRow>(animate); },
            [owner, source](Element& view, std::size_t index) {
                const auto combo = std::static_pointer_cast<ComboBox>(owner.lock());
                if (!combo || index >= combo->items_.size()) {
                    return;
                }
                auto& row = static_cast<ComboBoxRow&>(view);
                static_cast<void>(row.SetFontSize(combo->GetFontSize()));
                row.Bind(
                    combo->items_[index],
                    combo->popup_text_,
                    combo->popup_hover_,
                    combo->popup_highlight_,
                    combo->popup_check_,
                    combo->selected_ == index,
                    index == combo->highlighted_);
                row.SetOnClick([owner, source, index] {
                    const auto popup = source.lock();
                    if (auto control = owner.lock(); control && popup) {
                        static_cast<ComboBox&>(*control).Choose(*popup, index);
                    }
                });
            })) {
        return false;
    }
    list->SetAccessibleRows(
        [owner](std::size_t index) {
            const auto combo = std::static_pointer_cast<ComboBox>(owner.lock());
            return combo && index < combo->items_.size() ? combo->items_[index] : std::string{};
        },
        [owner, source](std::size_t index) {
            if (auto combo = owner.lock()) {
                if (auto popup = source.lock()) {
                    static_cast<ComboBox&>(*combo).Choose(*popup, index);
                }
            }
        });
    if (!panel->AddChild(list) ||
        !Popup::OpenToolWindow(
            *this, panel, GetOptionsExtent(), {}, false, RenderMode::CPU, popup_gap_)) {
        return false;
    }
    list_ = list;
    if (animate) {
        Popup::AnimateContent(*list);
    }
    Invalidate();
    list->ScrollToIndex(highlighted_);
    static_cast<void>(RequestFocus());
    return IsOpen();
}

/**
 * @brief Reconfigure the options panel's placement gap.
 * @param gap Logical clearance between the control and options.
 * @return True for finite values from zero to 64.
 */
bool ComboBox::SetOptionsGap(float gap) {
    if (!std::isfinite(gap) || gap < 0 || gap > 64) {
        return false;
    }
    if (popup_gap_ != gap) {
        CloseOptions();
        popup_gap_ = gap;
    }
    return true;
}

/**
 * @brief Change animation policy before opening the next options popup.
 * @param enabled True to allow motion when the platform supports it.
 */
void ComboBox::SetPopupAnimationEnabled(bool enabled) {
    if (popup_animation_enabled_ != enabled) {
        CloseOptions();
        popup_animation_enabled_ = enabled;
    }
}

/**
 * @brief Dismiss this control's popup and invalidate its weak row source.
 */
void ComboBox::CloseOptions() {
    if (!list_.expired()) {
        Invalidate();
    }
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
 * @brief Populate the semantic description consumed by the platform accessibility bridge.
 * @param node Node being processed in the hierarchy.
 */
void ComboBox::DescribeAccessibility(AccessibilityNode& node) const {
    node.name_     = placeholder_.empty() ? GetText() : placeholder_;
    node.expanded_ = IsOpen();
    if (node.query_ == AccessibilityQuery::FULL) {
        node.value_ = selected_ ? items_[*selected_] : std::string{};
    }
}

/**
 * @brief Update the accessible expanded.
 * @param expanded Expanded for accessible expanded.
 * @return True if the change to accessible expanded was accepted.
 */
bool ComboBox::SetAccessibleExpanded(bool expanded) {
    if (expanded == IsOpen()) {
        return true;
    }
    if (expanded && items_.empty()) {
        return false;
    }
    Activate();
    return expanded == IsOpen();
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
 * @brief Paint the consistent stock disclosure mark without loading an SVG per palette.
 * @param canvas Local drawing destination.
 * @param bounds Logical control bounds.
 */
void ComboBox::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    Button::OnDraw(canvas, bounds);
    if (!custom_icon_ && bounds.width() >= 20) {
        const auto x =
            GetWritingDirection() == YGDirectionRTL ? bounds.left() + 12 : bounds.right() - 12;
        const auto color = IsEnabled() ? indicator_ : SkColorSetA(indicator_, 130);
        if (HasRelief() && bounds.height() >= 21 && bounds.width() >= 26) {
            const auto  y = bounds.centerY();
            const float r = std::min(9.f, bounds.height() * .5f - 2);
            const auto  chip =
                SkRRect::MakeRectXY(SkRect::MakeLTRB(x - r, y - r, x + r, y + r), 4, 4);
            SkPaint paint;
            paint.setAntiAlias(true);
            paint.setColor(IsEnabled() ? color : 0x887D828B);
            canvas.drawRRect(chip, paint);
            if (IsEnabled()) {
                Detail::ControlRelief(canvas, chip, IsArmed() || IsOpen());
            }
            paint.setStrokeCap(SkPaint::kRound_Cap);
            paint.setStrokeWidth(1.4f);
            paint.setColor(SK_ColorWHITE);
            for (float dir : {-1.f, 1.f}) {
                canvas.drawLine(x - 2.6f, y + dir * 1.8f, x, y + dir * 4.2f, paint);
                canvas.drawLine(x, y + dir * 4.2f, x + 2.6f, y + dir * 1.8f, paint);
            }
            return;
        }
        Detail::DrawControlChevron(canvas, {x, bounds.centerY()}, color, IsOpen() ? 180 : 0);
    }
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
