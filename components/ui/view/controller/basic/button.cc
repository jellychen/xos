/**
 * @file button.cc
 * @brief Implements pointer activation and Skia painting for buttons.
 */

#include "button.h"
#include "../../model/command.h"
#include "../../../renderer/control-relief.h"

#include "../../attr/attributes.h"
#if !defined(XOS_UI_DISABLE_VIEW_IMAGE)
#include "image.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_SVG)
#include "svg.h"
#endif

#include "include/core/SkImage.h"
#include "include/core/SkColorFilter.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRRect.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace XOS::UI {

/**
 * @brief Command and subscription retained while the button is bound.
 */
struct Button::CommandLink {
    /**
     * @brief Action associated with user activation.
     */
    std::shared_ptr<Command> action_;

    /**
     * @brief Subscription that keeps the button synchronized with its command.
     */
    Observation changed_;
};

/**
 * @brief Share the title, enabled and checked states of one application command.
 * @param command Command associated with this action.
 * @return True if the change to command was accepted.
 */
bool Button::SetCommand(std::shared_ptr<Command> command) {
    if (GetCommand() == command) {
        return true;
    }
    if (!command) {
        command_.reset();
        return true;
    }
    const auto weak = weak_from_this();
    if (weak.expired()) {
        return false;
    }
    auto link      = std::make_shared<CommandLink>();
    link->action_  = std::move(command);
    link->changed_ = link->action_->Observe([weak] {
        if (const auto view = weak.lock()) {
            static_cast<Button&>(*view).SyncCommand();
        }
    });
    command_       = std::move(link);
    SyncCommand();
    return true;
}

/**
 * @brief Read the command.
 * @return Shared command, or null if unavailable.
 */
std::shared_ptr<Command> Button::GetCommand() const noexcept {
    return command_ ? command_->action_ : nullptr;
}

/**
 * @brief Let compact controls retain an accessible title while drawing only an icon.
 * @param command Command associated with this action.
 */
void Button::UpdateCommandTitle(const Command& command) {
    SetText(command.GetTitle());
}

/**
 * @brief Refresh this control from its associated command.
 */
void Button::SyncCommand() {
    if (const auto command = GetCommand()) {
        UpdateCommandTitle(*command);
        SetVisualState(ElementState::CHECKED, command->IsChecked());
        SetEnabled(command->IsEnabled());
    }
}

namespace {

/**
 * @brief Declarative property names.
 */
constexpr char kSvgIconAttribute[]        = "svg-icon";
constexpr char kIconSrcAttribute[]        = "icon-src";
constexpr char kSvgIconSrcAttribute[]     = "svg-icon-src";
constexpr char kIconPositionAttribute[]   = "icon-position";
constexpr char kIconSizeAttribute[]       = "icon-size";
constexpr char kIconGapAttribute[]        = "icon-gap";
constexpr char kEnabledAttribute[]        = "enabled";
constexpr char kButtonColorAttribute[]    = "button-color";
constexpr char kPressedColorAttribute[]   = "pressed-color";
constexpr char kDisabledColorAttribute[]  = "disabled-color";
constexpr char kFocusRingColorAttribute[] = "focus-ring-color";
constexpr char kFocusRingWidthAttribute[] = "focus-ring-width";

/**
 * @brief Text, formats and tokens used by this implementation.
 */
constexpr char kLeading[]  = "leading";
constexpr char kTrailing[] = "trailing";
constexpr char kInherit[]  = "inherit";

/**
 * @brief Event names used to route actions through the view tree.
 */
constexpr char kClickEvent[] = "click";

}

/**
 * @brief Initialize button text and minimum Yoga tap area.
 * @param text Initial UTF-8 caption.
 */
Button::Button(std::string_view text) : Label(text) {
    SetDefaultTextColor(SK_ColorWHITE);
    static_cast<void>(SetCornerRadius(6));
    EditLayout([](YGNodeRef node) {
        YGNodeStyleSetMinHeight(node, 26);
        YGNodeStyleSetPadding(node, YGEdgeHorizontal, 9);
        YGNodeStyleSetPadding(node, YGEdgeVertical, 4);
    });
}

/**
 * @brief Accept visual and interaction properties for a button.
 * @param name Declarative property identifier.
 * @param value String value to parse.
 * @return True for recognized valid attributes.
 */
bool Button::SetAttribute(std::string_view name, std::string_view value) {
    if (name == "borderless") {
        const auto enabled = Detail::ParseBoolean(value);
        if (!enabled) {
            return false;
        }
        SetBorderless(*enabled);
        return true;
    }
    if (name == "icon") {
        const auto glyph = Detail::ParseControlGlyph(value);
        if (!glyph) {
            return false;
        }
        if (*glyph != glyph_ || icon_) {
            icon_.reset();
            glyph_ = *glyph;
            InvalidateMeasurement();
        }
        return true;
    }
    if (name == "raised") {
        const auto enabled = Detail::ParseBoolean(value);
        if (!enabled) {
            return false;
        }
        SetRelief(*enabled);
        return true;
    }
    if (name == "icon-color") {
        const auto color = Detail::ParseColor(value);
        if (!color && value != "original") {
            return false;
        }
        if (color != icon_color_) {
            icon_color_ = color;
            InvalidateAppearance();
        }
        return true;
    }
    if (name == kSvgIconAttribute) {
        return SetSvgIcon(value);
    }
#if !defined(XOS_UI_DISABLE_VIEW_IMAGE)
    if (name == kIconSrcAttribute) {
        auto icon = std::make_unique<ImageView>();
        if (!icon->LoadFile(value)) {
            return false;
        }
        SetIconView(std::move(icon));
        return true;
    }
#endif
#if !defined(XOS_UI_DISABLE_VIEW_SVG)
    if (name == kSvgIconSrcAttribute) {
        auto icon = std::make_unique<SvgView>();
        if (!icon->LoadFile(value)) {
            return false;
        }
        SetIconView(std::move(icon));
        return true;
    }
#endif
    if (name == kIconPositionAttribute) {
        if (value != kLeading && value != kTrailing) {
            return false;
        }
        if (trailing_icon_ == (value == kTrailing)) {
            return true;
        }
        trailing_icon_ = value == kTrailing;
        Invalidate();
        return true;
    }
    if (name == kIconSizeAttribute) {
        if (value == "auto") {
            return SetIconSize(std::nullopt);
        }
        const auto number = Detail::ParseNumber(value);
        return number && SetIconSize(*number);
    }
    if (name == kIconGapAttribute) {
        if (auto number = Detail::ParseNumber(value); number && *number >= 0) {
            if (icon_gap_ == *number) {
                return true;
            }
            icon_gap_ = *number;
            InvalidateMeasurement();
            return true;
        }
        return false;
    }
    if (name == kEnabledAttribute) {
        if (auto enabled = Detail::ParseBoolean(value)) {
            SetEnabled(*enabled);
            return true;
        }
        return false;
    }
    if (name == kButtonColorAttribute) {
        if (auto color = Detail::ParseColor(value)) {
            SetButtonColor(*color);
            return true;
        }
        return false;
    }
    if (name == kPressedColorAttribute || name == kDisabledColorAttribute) {
        auto& state = name == kPressedColorAttribute ? pressed_color_ : disabled_color_;
        if (value == kInherit) {
            if (!state) {
                return true;
            }
            state.reset();
        } else if (const auto color = Detail::ParseColor(value)) {
            if (state == *color) {
                return true;
            }
            state = *color;
        } else {
            return false;
        }
        Invalidate();
        return true;
    }
    if (name == kFocusRingColorAttribute) {
        if (const auto color = Detail::ParseColor(value)) {
            if (explicit_focus_color_ && focus_ring_color_ == *color) {
                return true;
            }
            explicit_focus_color_ = true;
            focus_ring_color_     = *color;
            Invalidate();
            return true;
        }
        return false;
    }
    if (name == kFocusRingWidthAttribute) {
        if (const auto width = Detail::ParseNumber(value); width && *width >= 0) {
            if (focus_ring_width_ == *width) {
                return true;
            }
            focus_ring_width_ = *width;
            Invalidate();
            return true;
        }
        return false;
    }
    return Label::SetAttribute(name, value);
}

/**
 * @brief Replace the semantic click callback.
 * @param callback New handler or an empty callback.
 */
void Button::SetOnClick(std::function<void()> callback) {
    click_ = callback ? std::make_shared<std::function<void()>>(std::move(callback)) : nullptr;
}

/**
 * @brief Change interaction state and clear an interrupted press.
 * @param enabled True to accept new pointer presses.
 */
void Button::SetEnabled(bool enabled) {
    if (!enabled && (pressed_ || armed_)) {
        pressed_ = false;
        armed_   = false;
        Invalidate();
    }
    Element::SetEnabled(enabled);
}

/**
 * @brief Install a raster image as the button's leading icon.
 * @param icon Shared Skia image, or null to clear.
 */
void Button::SetIcon(sk_sp<SkImage> icon) {
    if (!icon) {
        SetIconView({});
        return;
    }
#if !defined(XOS_UI_DISABLE_VIEW_IMAGE)
    auto view = std::make_unique<ImageView>();
    view->SetImage(std::move(icon));
    SetIconView(std::move(view));
#endif
}

/**
 * @brief Load a vector icon with the same SVG renderer used by SvgView.
 * @param source Complete SVG document.
 * @return True on successful parsing.
 */
bool Button::SetSvgIcon(std::string_view source) {
#if !defined(XOS_UI_DISABLE_VIEW_SVG)
    auto icon = std::make_unique<SvgView>();
    if (!icon->SetSvg(source)) {
        return false;
    }
    SetIconView(std::move(icon));
    return true;
#else
    static_cast<void>(source);
    return false;
#endif
}

/**
 * @brief Replace the button's icon and update its Yoga measurement.
 * @param icon Owned icon view.
 */
void Button::SetIconView(std::unique_ptr<Element> icon) {
    if (icon) {
        /*
         * Force the detached view to fill the icon's square; the asset fits within it.
         */
        icon->EditLayout([](YGNodeRef node) {
            YGNodeStyleSetWidthPercent(node, 100);
            YGNodeStyleSetHeightPercent(node, 100);
        });
    }
    glyph_ = Detail::ControlGlyph::NONE;
    icon_  = std::move(icon);
    InvalidateMeasurement();
}

/**
 * @brief Set a fixed icon size in logical pixels, or restore automatic sizing with
 * std::nullopt.
 * @param size Icon size to apply.
 * @return True if the change to icon size was accepted.
 */
bool Button::SetIconSize(std::optional<float> size) noexcept {
    if (size && (!std::isfinite(*size) || *size < 0)) {
        return false;
    }
    const float value = size.value_or(-1);
    if (icon_size_ != value) {
        icon_size_ = value;
        InvalidateMeasurement();
    }
    return true;
}

/**
 * @brief Resolved size before clipping to the available content area.
 * @return The current icon size.
 */
float Button::GetIconSize() const noexcept {
    if (icon_size_ >= 0) {
        return icon_size_;
    }
    const float font = GetFontSize();
    if (GetText().empty()) {
        return std::clamp(font + 2.f, 14.f, 18.f);
    }
    return std::max(font - 1.f, font * .85f);
}

/**
 * @brief Use the same resolved metrics for layout and drawing, including runtime font changes.
 * @return Measured intrinsic content size.
 */
SkSize Button::MeasureContent() const {
    if ((!icon_ && glyph_ == Detail::ControlGlyph::NONE) || icon_size_ == 0) {
        return Label::MeasureContent();
    }
    const auto side = GetIconSize();
    if (GetText().empty()) {
        return SkSize::Make(side, side);
    }
    const auto label = Label::MeasureContent();
    return SkSize::Make(
        std::ceil(label.width()) + icon_gap_ + side, std::max(label.height(), side));
}

/**
 * @brief Fill a rounded background and draw a centered caption.
 * @param canvas Borrowed local canvas.
 * @param bounds Button bounds in logical pixels.
 */
void Button::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    const bool enabled = IsEnabled();
    const auto state   = !enabled ? disabled_color_ : IsArmed() ? pressed_color_ : std::nullopt;

    /*
     * Legacy pressed-color without a pressed style still arms synchronously.
     */
    const bool directPress = enabled && armed_ && !GetStates().Has(ElementState::PRESSED);
    if (IsBorderless()) {
        const float press = directPress ? 1.f : GetStateWeight(ElementState::PRESSED);
        const float hover = GetStateWeight(ElementState::HOVER);
        const auto  ink   = GetTextColor();
        const bool  dark  = SkColorGetR(ink) + SkColorGetG(ink) + SkColorGetB(ink) > 430;
        const float alpha = std::lerp((dark ? 22.f : 14.f) * hover, dark ? 40.f : 28.f, press);
        if (enabled && alpha > 0) {
            SkPaint paint;
            paint.setAntiAlias(true);
            paint.setColor(
                SkColorSetA(dark ? SK_ColorWHITE : 0xff122038, static_cast<unsigned>(alpha)));
            canvas.drawRRect(GetPaintOutline(bounds), paint);
        }
    } else if (
        (directPress && state) || (!GetStateBackground() && (state || !HasBackgroundGradient()))) {
        SkPaint paint;
        paint.setAntiAlias(true);
        paint.setColor(state.value_or(button_color_));
        if (!state && (!enabled || (!HasRelief() && IsArmed()))) {
            paint.setAlphaf(paint.getAlphaf() * (enabled ? 0.75f : 0.4f));
        }
        canvas.drawRRect(GetPaintOutline(bounds), paint);
    }
    if (enabled && HasRelief() && !IsBorderless()) {
        const auto press = directPress ? 1.f : GetStateWeight(ElementState::PRESSED);
        Detail::ControlRelief(
            canvas, GetPaintOutline(bounds), press, GetStateWeight(ElementState::HOVER));
    }
    const float focus     = (IsBorderless() || HasRelief()) && HasPointerFocus()
                                ? 0
                                : GetStateWeight(ElementState::FOCUS);
    const float ringWidth = focus_ring_width_;
    if (enabled && focus > 0 && ringWidth > 0 && HasActiveWindow()) {
        const bool useAccent = IsBorderless() && !explicit_focus_color_ && AcceptsFocus();
        const auto color     = useAccent ? GetWindowAppearance().accent_ : focus_ring_color_;
        const auto inset     = 1 + ringWidth / 2;
        auto       ring      = GetPaintOutline(bounds);
        ring.inset(inset, inset);
        if (!ring.isEmpty() && SkColorGetA(color) != 0) {
            SkPaint paint;
            paint.setAntiAlias(true);
            paint.setColor(color);
            paint.setAlphaf(paint.getAlphaf() * focus);
            paint.setStyle(SkPaint::kStroke_Style);
            paint.setStrokeWidth(ringWidth);
            canvas.drawRRect(ring, paint);
        }
    }
    const auto content = GetLayoutContentBounds();
    if (content.isEmpty()) {
        return;
    }
    SkAutoCanvasRestore restoreContent(&canvas, true);
    canvas.clipRect(content);
    if ((!icon_ && glyph_ == Detail::ControlGlyph::NONE) || icon_size_ == 0) {
        DrawText(canvas, content, !trailing_icon_ || IsBorderless());
        return;
    }
    const auto iconSize = std::min({GetIconSize(), content.height(), content.width()});
    const auto gap      = GetText().empty() ? 0 : icon_gap_;
    const bool rtl      = GetWritingDirection() == YGDirectionRTL;

    /*
     * Align the complete group. Extra width belongs outside the group, never
     * inside the requested icon gap, including trailing icons and RTL text.
     */
    const float textWidth  = GetText().empty() ? 0 : std::ceil(Label::MeasureContent().width());
    const float total      = std::min(content.width(), textWidth + gap + iconSize);
    const auto  alignment  = GetHorizontalAlignment();
    const float start      = alignment == Alignment::LEFT    ? content.left()
                             : alignment == Alignment::RIGHT ? content.right() - total
                                                             : content.centerX() - total * .5f;
    const bool  iconRight  = rtl != trailing_icon_;
    const float iconX      = iconRight ? start + total - iconSize : start;
    const auto  textBounds = SkRect::MakeLTRB(
        iconRight ? start : iconX + iconSize + gap,
        content.top(),
        iconRight ? iconX - gap : start + total,
        content.bottom());
    if (glyph_ != Detail::ControlGlyph::NONE) {
        auto ink = icon_color_.value_or(GetTextColor());
        if (!enabled) {
            const auto dimmed = SkColorSetA(ink, SkColorGetA(ink) * 115 / 255);
            ink               = icon_color_ ? dimmed : DisabledInk(dimmed);
        }
        Detail::DrawControlGlyph(
            canvas, glyph_, {iconX + iconSize / 2, content.centerY()}, iconSize, ink);
    } else {
        const auto viewport = SkSize::Make(iconSize, iconSize);
        if (icon_->NeedsLayout(viewport)) {
            icon_->Layout(viewport);
        }
        SkAutoCanvasRestore restoreIcon(&canvas, true);
        canvas.translate(iconX, content.centerY() - iconSize / 2);
        if (icon_color_ || !enabled) {
            SkPaint paint;
            if (icon_color_) {
                paint.setColorFilter(SkColorFilters::Blend(*icon_color_, SkBlendMode::kSrcIn));
            }
            if (!enabled) {
                paint.setAlpha(115);
            }
            const auto bounds = SkRect::MakeWH(iconSize, iconSize);
            canvas.saveLayer(&bounds, &paint);
        }
        icon_->Paint(canvas);
    }
    if (!textBounds.isEmpty()) {
        SkAutoCanvasRestore restoreText(&canvas, true);
        canvas.clipRect(textBounds);
        DrawText(canvas, textBounds, false);
    }
}

/**
 * @brief Activate only when a tracked press completes inside the current rectangle.
 * @param event Local primary-pointer event.
 * @return True while the gesture belongs to this control.
 */
bool Button::OnPointer(const PointerEvent& event) {
    if (!IsEnabled() && event.type_ != PointerEvent::Type::CANCEL) {
        return false;
    }
    switch (event.type_) {
    case PointerEvent::Type::DOWN:
        pressed_ = true;
        armed_   = true;
        Invalidate();
        return true;
    case PointerEvent::Type::UP:
        if (std::exchange(pressed_, false)) {
            armed_ = false;
            Invalidate();
            if (ContainsLocalPoint(SkPoint::Make(event.x_, event.y_))) {
                Activate();
            }
            return true;
        }
        return false;
    case PointerEvent::Type::CANCEL:
        if (std::exchange(pressed_, false)) {
            armed_ = false;
            Invalidate();
            return true;
        }
        return false;
    case PointerEvent::Type::MOVE:
        if (pressed_) {
            const bool inside = ContainsLocalPoint(SkPoint::Make(event.x_, event.y_));
            if (armed_ != inside) {
                armed_ = inside;
                Invalidate();
            }
        }
        return pressed_;
    case PointerEvent::Type::CONTEXT_MENU:
    case PointerEvent::Type::SCROLL:       return false;
    }
    return false;
}

/**
 * @brief Report whether the button participates in keyboard navigation.
 * @return True while enabled.
 */
bool Button::AcceptsFocus() const noexcept {
    return IsEnabled();
}

/**
 * @brief Offer a pointing hand for buttons that can be activated.
 * @return POINTER when enabled, or AUTO for a passive button.
 */
CursorKind Button::GetDefaultCursorKind() const noexcept {
    return IsEnabled() ? CursorKind::POINTER : CursorKind::AUTO;
}

/**
 * @brief Sample the active fill transition for the current frame.
 * @param state State to apply.
 * @return The matching value, or no value if unavailable.
 */
std::optional<SkColor> Button::ResolveTransitionFill(ElementStates state) const noexcept {
    if (state.Has(ElementState::PRESSED) && pressed_color_) {
        return pressed_color_;
    }
    if (state.Has(ElementState::DISABLED) && disabled_color_) {
        return disabled_color_;
    }
    return Element::ResolveTransitionFill(state);
}

/**
 * @brief Start hover transitions at the computed normal button fill.
 * @return Solid button or inherited background, or empty for layered fills.
 */
std::optional<SkColor> Button::GetBaseTransitionFill() const noexcept {
    const auto backing = Element::GetBaseTransitionFill();
    if (!backing) {
        return {};
    }
    if (SkColorGetA(button_color_) == SK_AlphaOPAQUE || SkColorGetA(*backing) == 0) {
        return button_color_;
    }
    return SkColorGetA(button_color_) == 0 ? backing : std::nullopt;
}

/**
 * @brief Track focus separately from a pointer gesture for the themed focus ring.
 * @param focused Current keyboard focus state.
 */
void Button::OnFocusChanged(bool focused) {
    if (focused_ != focused) {
        focused_ = focused;
        if (SkColorGetA(focus_ring_color_) != 0) {
            Invalidate();
        }
    }
}

/**
 * @brief Activate enabled buttons from keyboard action keys.
 * @param event Portable key command.
 * @return True when the button consumed the command.
 */
bool Button::OnTextInput(const TextInputEvent& event) {
    if (!IsEnabled() || event.type_ != TextInputEvent::Type::COMMAND ||
        (event.command_ != TextCommand::ACTIVATE && event.command_ != TextCommand::ENTER)) {
        return false;
    }
    Activate();
    return true;
}

/**
 * @brief Invoke the installed semantic action.
 */
void Button::Activate() {
    DispatchClick();
}

/**
 * @brief Preserve click routing for controls which specialize the default activation.
 * @return True when the click was not canceled.
 */
bool Button::DispatchClick() {
    const auto command = command_;
    const auto click   = click_;
    if (!EmitEvent(kClickEvent)) {
        return false;
    }
    if (command && (command != command_ || !IsEnabled() || !command->action_->Invoke())) {
        return false;
    }
    if (click) {
        (*click)();
    }
    return true;
}

/**
 * @brief Apply a new base button fill.
 * @param color Normal-state sRGB fill.
 */
void Button::SetButtonColor(SkColor color) noexcept {
    if (button_color_ != color) {
        button_color_ = color;
        Invalidate();
    }
}

/**
 * @brief Read the current themed fill.
 * @return ARGB button accent.
 */
SkColor Button::GetButtonColor() const noexcept {
    return button_color_;
}

/**
 * @brief Read the shared focus ring tint.
 * @return Ring color in ARGB.
 */
SkColor Button::GetFocusRingColor() const noexcept {
    return focus_ring_color_;
}

/**
 * @brief Read captured pointer activation state for specialized button art.
 * @return True while a pointer press is armed.
 */
bool Button::IsArmed() const noexcept {
    return armed_ || GetState() == ElementState::PRESSED;
}

/**
 * @brief Identify Button to native accessibility clients.
 * @return The semantic role for this control.
 */
AccessibilityRole Button::GetAccessibilityRole() const noexcept {
    return AccessibilityRole::BUTTON;
}

/**
 * @brief Describe the control using its current displayed text or state.
 * @param node Snapshot receiving the exposed values.
 */
void Button::DescribeAccessibility(AccessibilityNode& node) const {
    node.name_ = GetText();
}

}
