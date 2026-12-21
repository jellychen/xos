/**
 * @file button.cc
 * @brief Implements pointer activation and Skia painting for buttons.
 */

#include "button.h"

#include "view/attr/attributes.h"
#if !defined(XOS_UI_DISABLE_VIEW_IMAGE)
#include "image.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_SVG)
#include "svg.h"
#endif

#include "include/core/SkImage.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRRect.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace XOS::UI {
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
    SetTextColor(SK_ColorWHITE);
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
        if (trailing_icon_ == (value == kTrailing)) return true;
        trailing_icon_ = value == kTrailing;
        Invalidate();
        return true;
    }
    if (name == kIconSizeAttribute || name == kIconGapAttribute) {
        if (auto number = Detail::ParseNumber(value); number && *number >= 0) {
            auto& current = name == kIconSizeAttribute ? icon_size_ : icon_gap_;
            if (current == *number) return true;
            current = *number;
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
            if (!state) return true;
            state.reset();
        } else if (const auto color = Detail::ParseColor(value)) {
            if (state == *color) return true;
            state = *color;
        } else {
            return false;
        }
        Invalidate();
        return true;
    }
    if (name == kFocusRingColorAttribute) {
        if (const auto color = Detail::ParseColor(value)) {
            if (focus_ring_color_ == *color) return true;
            focus_ring_color_ = *color;
            Invalidate();
            return true;
        }
        return false;
    }
    if (name == kFocusRingWidthAttribute) {
        if (const auto width = Detail::ParseNumber(value); width && *width >= 0) {
            if (focus_ring_width_ == *width) return true;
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
        // Force the detached view to fill the icon's square; the asset fits within it.
        icon->EditLayout([](YGNodeRef node) {
            YGNodeStyleSetWidthPercent(node, 100);
            YGNodeStyleSetHeightPercent(node, 100);
        });
    }
    icon_ = std::move(icon);
    InvalidateMeasurement();
}

/**
 * @brief Measure text, icon and spacing as one logical row.
 * @return Natural size of the combined content.
 */
SkSize Button::MeasureContent() const {
    const auto label = Label::MeasureContent();
    if (!icon_ || icon_size_ <= 0) {
        return label;
    }
    const float gap = GetText().empty() ? 0 : icon_gap_;
    return SkSize::Make(
        std::ceil(label.width()) + gap + icon_size_, std::max(label.height(), icon_size_));
}

/**
 * @brief Fill a rounded background and draw a centered caption.
 * @param canvas Borrowed local canvas.
 * @param bounds Button bounds in logical pixels.
 */
void Button::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    const bool enabled = IsEnabled();
    const auto state   = !enabled ? disabled_color_ : armed_ ? pressed_color_ : std::nullopt;
    if (state || (!GetStateBackground() && !HasBackgroundGradient())) {
        SkPaint paint;
        paint.setAntiAlias(true);
        paint.setColor(state.value_or(button_color_));
        if (!state && (!enabled || armed_)) {
            paint.setAlphaf(paint.getAlphaf() * (enabled ? 0.75f : 0.4f));
        }
        canvas.drawRRect(GetPaintOutline(bounds), paint);
    }
    if (enabled && focused_ && focus_ring_width_ > 0 && SkColorGetA(focus_ring_color_) != 0 &&
        HasActiveWindow()) {
        const auto inset = 1 + focus_ring_width_ / 2;
        auto       ring  = GetPaintOutline(bounds);
        ring.inset(inset, inset);
        if (!ring.isEmpty()) {
            SkPaint paint;
            paint.setAntiAlias(true);
            paint.setColor(focus_ring_color_);
            paint.setStyle(SkPaint::kStroke_Style);
            paint.setStrokeWidth(focus_ring_width_);
            canvas.drawRRect(ring, paint);
        }
    }
    const auto content = GetLayoutContentBounds();
    if (content.isEmpty()) {
        return;
    }
    SkAutoCanvasRestore restoreContent(&canvas, true);
    canvas.clipRect(content);
    if (!icon_ || icon_size_ <= 0) {
        DrawText(canvas, content, !trailing_icon_);
        return;
    }
    const auto iconSize   = std::min({icon_size_, content.height(), content.width()});
    const auto gap        = GetText().empty() ? 0 : icon_gap_;
    const bool rtl        = GetWritingDirection() == YGDirectionRTL;
    auto       textBounds = content;
    float      iconX;
    if (trailing_icon_) {
        iconX = rtl ? content.left() : content.right() - iconSize;
        if (rtl) {
            textBounds.fLeft += iconSize + gap;
        } else {
            textBounds.fRight -= iconSize + gap;
        }
    } else {
        const auto textWidth = Label::MeasureContent().width();
        // SkParagraph lays out ellipsized text in whole logical pixels.
        const auto total     = std::min(content.width(), std::ceil(textWidth) + gap + iconSize);
        const auto alignment = GetHorizontalAlignment();
        const auto start     = alignment == Alignment::LEFT    ? content.left()
                               : alignment == Alignment::RIGHT ? content.right() - total
                                                               : content.centerX() - total / 2;
        iconX                = rtl ? start + total - iconSize : start;
        textBounds.fLeft     = rtl ? start : iconX + iconSize + gap;
        textBounds.fRight    = rtl ? iconX - gap : start + total;
        if (alignment == Alignment::LEFT && !rtl) {
            textBounds.fRight = content.right();
        } else if (alignment == Alignment::RIGHT && rtl) {
            textBounds.fLeft = content.left();
        }
    }
    icon_->Layout(SkSize::Make(iconSize, iconSize));
    {
        SkAutoCanvasRestore restoreIcon(&canvas, true);
        canvas.translate(iconX, content.centerY() - iconSize / 2);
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
 * @brief Start hover transitions at the computed normal button fill.
 * @return Solid button or inherited background, or empty for layered fills.
 */
std::optional<SkColor> Button::GetBaseTransitionFill() const noexcept {
    const auto backing = Element::GetBaseTransitionFill();
    if (!backing || !IsEnabled()) {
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
    const auto click = click_;
    if (!EmitEvent(kClickEvent)) {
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
    return armed_;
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
