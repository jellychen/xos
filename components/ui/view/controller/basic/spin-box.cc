/**
 * @file spin-box.cc
 * @brief Implements exact decimal stepping with a Yoga editor and Skia buttons.
 */

#include "spin-box.h"

#include "decimal-units.h"
#include "spin-box-editor.h"
#include "../../attr/attributes.h"
#include "../../../renderer/control-glyph.h"
#include "../../../renderer/paint-border-style.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"

#include <algorithm>
#include <charconv>
#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief Declarative property names.
 */
constexpr char kMaxLengthAttribute[]      = "max-length";
constexpr char kDecimalsAttribute[]       = "decimals";
constexpr char kRangeAttribute[]          = "range";
constexpr char kStepAttribute[]           = "step";
constexpr char kValueAttribute[]          = "value";
constexpr char kWrappingAttribute[]       = "wrapping";
constexpr char kRailColorAttribute[]      = "rail-color";
constexpr char kArrowColorAttribute[]     = "arrow-color";
constexpr char kPressedColorAttribute[]   = "pressed-color";
constexpr char kFocusRingColorAttribute[] = "focus-ring-color";
constexpr char kFontSizeAttribute[]       = "font-size";
constexpr char kFontFamilyAttribute[]     = "font-family";
constexpr char kFontWeightAttribute[]     = "font-weight";
constexpr char kFontStyleAttribute[]      = "font-style";
constexpr char kTextColorAttribute[]      = "text-color";
constexpr char kAccentColorAttribute[]    = "accent-color";
constexpr char kOutlineColorAttribute[]   = "outline-color";
constexpr char kOutlineWidthAttribute[]   = "outline-width";

/**
 * @brief Default values and palette entries.
 */
constexpr char kDefaultMaxLength[] = "64";
constexpr char kBorderColor[]      = "border-color";
constexpr char kBorderWidth[]      = "border-width";

/**
 * @brief Event names used to route actions through the view tree.
 */
constexpr char kValueChangedEvent[] = "value-changed";

/**
 * @brief Logical width of the two-arrow stepper rail.
 */
constexpr float kRailWidth = 22;

/**
 * @brief ASCII whitespace allowed around declarative range endpoints.
 */
constexpr std::string_view kWhitespace = " \t\r\n";

/**
 * @brief Remove whitespace surrounding one numeric token.
 * @param value Borrowed attribute value.
 * @return Trimmed token or an empty view.
 */
std::string_view Trim(std::string_view value) noexcept {
    const auto first = value.find_first_not_of(kWhitespace);
    return first == std::string_view::npos
               ? std::string_view{}
               : value.substr(first, value.find_last_not_of(kWhitespace) - first + 1);
}

/**
 * @brief Convert a pointer hit into one of the step directions.
 * @param rail Bounds of the button column in composite coordinates.
 * @param event Pointer event in the same coordinates.
 * @return One for the upper button, minus one for the lower button, or zero outside.
 */
int HitButton(const SkRect& rail, const PointerEvent& event) noexcept {
    return rail.contains(event.x_, event.y_) ? (event.y_ < rail.centerY() ? 1 : -1) : 0;
}

}

/**
 * @brief Create the integer variant of the common numeric stepper.
 */
SpinBox::SpinBox() : SpinBox(0) {
}

/**
 * @brief Lay out one single-line editor and a fixed-width arrow rail with Yoga.
 * @param decimals Initial fractional precision.
 */
SpinBox::SpinBox(unsigned decimals)
    : editor_(std::make_shared<Detail::SpinBoxEditor>(*this)), rail_(std::make_shared<Element>()) {
    EditLayout([](YGNodeRef node) {
        YGNodeStyleSetFlexDirection(node, YGFlexDirectionRow);
        YGNodeStyleSetMinHeight(node, 26);
    });
    editor_->EditLayout([](YGNodeRef node) {
        YGNodeStyleSetFlexGrow(node, 1);
        YGNodeStyleSetFlexShrink(node, 1);
    });
    rail_->EditLayout([](YGNodeRef node) {
        YGNodeStyleSetWidth(node, kRailWidth);
        YGNodeStyleSetFlexShrink(node, 0);
    });
    SetBackground(SK_ColorWHITE);
    SetCornerRadius(6);
    SetClipToOutline(true);
    SetBorder(1, SkColorSetRGB(203, 213, 225));
    ElementGroup::InsertChild(0, editor_);
    ElementGroup::InsertChild(1, rail_);
    editor_->SetAttribute(kMaxLengthAttribute, kDefaultMaxLength);
    static_cast<void>(editor_->SetInputType(TextField::InputType::INTEGER));
    static_cast<void>(SetDecimals(decimals));
    RefreshEditor();
}

/**
 * @brief Remove the editor's borrowed reference before releasing the composite.
 */
SpinBox::~SpinBox() {
    editor_->ClearOwner();
}

/**
 * @brief Apply fixed-point numeric configuration and the component's theme properties.
 * @param name Declarative property name.
 * @param value Attribute token.
 * @return True when the property is valid for this stepper.
 */
bool SpinBox::SetAttribute(std::string_view name, std::string_view value) {
    if (name == "accessibility-label") {
        return editor_->SetAttribute(name, value);
    }
    if (name == kDecimalsAttribute) {
        if (value.empty()) {
            return false;
        }
        unsigned    decimals = 0;
        const auto* end      = value.data() + value.size();
        const auto  result   = std::from_chars(value.data(), end, decimals);
        return result.ec == std::errc{} && result.ptr == end && SetDecimals(decimals);
    }
    if (name == kRangeAttribute) {
        value            = Trim(value);
        const auto split = value.find_first_of(kWhitespace);
        if (split == std::string_view::npos) {
            return false;
        }
        const auto minimum = Detail::ParseDecimalUnits(value.substr(0, split), decimals_);
        const auto maximum = Detail::ParseDecimalUnits(Trim(value.substr(split)), decimals_);
        return minimum && maximum && SetRangeUnits(*minimum, *maximum);
    }
    if (name == kStepAttribute || name == kValueAttribute) {
        const auto units = Detail::ParseDecimalUnits(value, decimals_);
        if (!units || *units < -Detail::kDecimalUnitLimit || *units > Detail::kDecimalUnitLimit) {
            return false;
        }
        if (name == kStepAttribute) {
            if (*units <= 0) {
                return false;
            }
            step_ = *units;
        } else {
            ApplyValue(*units, false);
        }
        return true;
    }
    if (name == kWrappingAttribute) {
        if (const auto wrapping = Detail::ParseBoolean(value)) {
            SetWrapping(*wrapping);
            return true;
        }
        return false;
    }
    if (name == kRailColorAttribute || name == kArrowColorAttribute ||
        name == kPressedColorAttribute || name == kFocusRingColorAttribute) {
        const auto color = Detail::ParseColor(value);
        if (!color) {
            return false;
        }
        if (name == kRailColorAttribute) {
            rail_color_ = *color;
        } else if (name == kArrowColorAttribute) {
            arrow_color_ = *color;
        } else if (name == kPressedColorAttribute) {
            pressed_color_ = *color;
        } else {
            focus_ring_color_ = *color;
        }
        Invalidate();
        return true;
    }
    if (name == kFontSizeAttribute || name == kFontFamilyAttribute ||
        name == kFontWeightAttribute || name == kFontStyleAttribute ||
        name == kTextColorAttribute || name == kAccentColorAttribute) {
        return editor_->SetAttribute(name, value);
    }
    if (name == kOutlineColorAttribute || name == kOutlineWidthAttribute) {
        return ElementGroup::SetAttribute(
            name == kOutlineColorAttribute ? kBorderColor : kBorderWidth, value);
    }
    return ElementGroup::SetAttribute(name, value);
}

/**
 * @brief Validate both endpoints before changing any numeric state.
 * @param minimum Finite lower bound.
 * @param maximum Finite upper bound.
 * @return True when both endpoints are valid at the current precision.
 */
bool SpinBox::SetRange(double minimum, double maximum) {
    const auto low  = Detail::ToDecimalUnits(minimum, decimals_);
    const auto high = Detail::ToDecimalUnits(maximum, decimals_);
    return minimum <= maximum && low && high && SetRangeUnits(*low, *high);
}

/**
 * @brief Set the step as an exact positive coefficient.
 * @param step Finite positive step in application units.
 * @return True if at least one unit at the current precision.
 */
bool SpinBox::SetStep(double step) {
    const auto units = Detail::ToDecimalUnits(step, decimals_);
    if (!units || *units <= 0) {
        return false;
    }
    step_ = *units;
    return true;
}

/**
 * @brief Silently synchronize a programmatic value with the editor and range.
 * @param value Finite programmatic value.
 * @return True when value can be represented.
 */
bool SpinBox::SetValue(double value) {
    const auto units = Detail::ToDecimalUnits(value, decimals_);
    if (!units) {
        return false;
    }
    ApplyValue(*units, false);
    return true;
}

/**
 * @brief Convert the committed coefficient only when exporting the value.
 * @return Committed numeric value.
 */
double SpinBox::GetValue() const noexcept {
    return static_cast<double>(value_) / static_cast<double>(Detail::GetDecimalScale(decimals_));
}

/**
 * @brief Requantize using exact decimal text and leave state untouched on overflow.
 * @param decimals New fractional precision.
 * @return True when all existing values fit the supported representation.
 */
bool SpinBox::SetDecimals(unsigned decimals) {
    if (decimals > Detail::kDecimalPrecisionLimit) {
        return false;
    }
    if (decimals == decimals_) {
        return true;
    }
    const auto rescale = [&](std::int64_t units) {
        return *Detail::ParseDecimalUnits(Detail::FormatDecimalUnits(units, decimals_), decimals);
    };
    const auto minimum = rescale(minimum_);
    const auto maximum = rescale(maximum_);
    const auto step    = std::max<std::int64_t>(1, rescale(step_));
    const auto value   = rescale(value_);
    if (minimum < -Detail::kDecimalUnitLimit || maximum > Detail::kDecimalUnitLimit ||
        step > Detail::kDecimalUnitLimit) {
        return false;
    }
    minimum_  = minimum;
    maximum_  = maximum;
    step_     = step;
    value_    = std::clamp(value, minimum, maximum);
    decimals_ = decimals;

    /*
     * Install the more permissive mode before writing a decimal, and the integer mode afterward.
     */
    if (decimals_) {
        static_cast<void>(editor_->SetInputType(TextField::InputType::NUMBER));
    }
    RefreshEditor();
    if (!decimals_) {
        static_cast<void>(editor_->SetInputType(TextField::InputType::INTEGER));
    }
    return true;
}

/**
 * @brief Update endpoint wrapping and refresh the arrow availability styling.
 * @param wrapping True when an endpoint advances to the opposite endpoint.
 */
void SpinBox::SetWrapping(bool wrapping) noexcept {
    if (wrapping_ != wrapping) {
        wrapping_ = wrapping;
        Invalidate();
    }
}

/**
 * @brief Keep the stepper's fixed editor and rail structure intact.
 * @param index Unused insertion index.
 * @param child Unused proposed child.
 * @return False for external insertions.
 */
bool SpinBox::InsertChild(std::size_t index, std::shared_ptr<Element> child) {
    static_cast<void>(index);
    static_cast<void>(child);
    return false;
}

/**
 * @brief Prevent reordering of the editor and rail.
 * @param from Unused source index.
 * @param to Unused target index.
 * @return False for external moves.
 */
bool SpinBox::MoveChild(std::size_t from, std::size_t to) {
    static_cast<void>(from);
    static_cast<void>(to);
    return false;
}

/**
 * @brief Keep the stepper's internal views attached.
 * @param child Unused child requested for removal.
 * @return Null for external removals.
 */
std::shared_ptr<Element> SpinBox::RemoveChild(const Element& child) {
    static_cast<void>(child);
    return {};
}

/**
 * @brief Commit an ordered bounded interval and refresh editor and arrow state.
 * @param minimum Lower endpoint in fixed-precision units.
 * @param maximum Upper endpoint in fixed-precision units.
 * @return True for an ordered supported interval.
 */
bool SpinBox::SetRangeUnits(std::int64_t minimum, std::int64_t maximum) {
    if (minimum > maximum || minimum < -Detail::kDecimalUnitLimit ||
        maximum > Detail::kDecimalUnitLimit) {
        return false;
    }
    minimum_ = minimum;
    maximum_ = maximum;
    value_   = std::clamp(value_, minimum_, maximum_);
    RefreshEditor();
    Invalidate();
    return true;
}

/**
 * @brief Synchronize rendering and editing before exposing a committed value to listeners.
 * @param units New value in fixed-precision units.
 * @param notify True for a user gesture or edit.
 */
void SpinBox::ApplyValue(std::int64_t units, bool notify) {
    const auto next    = std::clamp(units, minimum_, maximum_);
    const auto changed = next != value_;
    value_             = next;
    RefreshEditor();
    if (changed) {
        Invalidate();
        if (notify) {
            static_cast<void>(EmitEvent(kValueChangedEvent, GetValue()));
        }
    }
}

/**
 * @brief Commit a complete draft and restore incomplete text to the last valid value.
 */
void SpinBox::CommitEditor() {
    ApplyValue(Detail::ParseDecimalUnits(editor_->GetText(), decimals_).value_or(value_), true);
}

/**
 * @brief Canonicalize the text only when necessary to preserve the editor's live selection.
 */
void SpinBox::RefreshEditor() {
    const auto text = Detail::FormatDecimalUnits(value_, decimals_);
    if (editor_->GetText() != text) {
        static_cast<void>(editor_->SetText(text));
    }
}

/**
 * @brief Take a bounded fixed-point step using the current valid draft if available.
 * @param direction Positive for increment or negative for decrement.
 */
void SpinBox::Step(int direction) {
    const auto draft   = Detail::ParseDecimalUnits(editor_->GetText(), decimals_).value_or(value_);
    const auto current = std::clamp(draft, minimum_, maximum_);
    if (wrapping_ && (direction > 0 ? current == maximum_ : current == minimum_)) {
        ApplyValue(direction > 0 ? minimum_ : maximum_, true);
    } else {
        ApplyValue(current + direction * step_, true);
    }
}

/**
 * @brief Paint two clear button targets and show endpoint or press state.
 * @param canvas Borrowed Skia canvas.
 * @param bounds Complete composite bounds in logical pixels.
 */
void SpinBox::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    auto rail = rail_->GetBounds();
    if (!rail.intersect(bounds)) {
        return;
    }
    if (rail.isEmpty()) {
        return;
    }
    SkPaint paint;
    paint.setColor(rail_color_);
    canvas.drawRect(rail, paint);
    for (const int direction : {1, -1}) {
        const auto button =
            direction > 0
                ? SkRect::MakeLTRB(rail.left(), rail.top(), rail.right(), rail.centerY())
                : SkRect::MakeLTRB(rail.left(), rail.centerY(), rail.right(), rail.bottom());
        if (armed_ && pressed_ == direction) {
            paint.setColor(pressed_color_);
            canvas.drawRect(button, paint);
        }
        const bool enabled = IsEnabled() && minimum_ != maximum_ &&
                             (wrapping_ || (direction > 0 ? value_ < maximum_ : value_ > minimum_));
        if (button.width() >= 9 && button.height() >= 6) {
            const auto color =
                enabled ? arrow_color_ : SkColorSetA(arrow_color_, SkColorGetA(arrow_color_) / 2);
            Detail::DrawControlChevron(
                canvas, {button.centerX(), button.centerY()}, color, direction > 0 ? 180 : 0);
        }
    }
    paint.setColor(ElementGroup::GetPaintBorder().color_);
    const bool rtl = GetWritingDirection() == YGDirectionRTL;
    if (rail.width() >= 9) {
        canvas.drawRect(
            SkRect::MakeXYWH(rtl ? rail.right() - 1 : rail.left(), rail.top(), 1, rail.height()),
            paint);
        canvas.drawRect(
            SkRect::MakeXYWH(rail.left() + 4, rail.centerY(), rail.width() - 8, 1), paint);
    }
}

/**
 * @brief Paint focus as the composite's sole outer border.
 * @return Current outer stroke appearance.
 */
Detail::PaintBorderStyle SpinBox::GetPaintBorder() const noexcept {
    auto border = ElementGroup::GetPaintBorder();
    if (editor_focused_ && IsEnabled() && SkColorGetA(focus_ring_color_) != 0 &&
        HasActiveWindow()) {
        border.color_ = focus_ring_color_;
    }
    return border;
}

/**
 * @brief Enable region-aware cursor selection for this control.
 * @return Default cursor for this control.
 */
CursorKind SpinBox::GetDefaultCursorKind() const noexcept {
    return CursorKind::ARROW;
}

/**
 * @brief Match the cursor to the active area or retained gesture.
 * @param position Pointer in local logical pixels.
 * @param captured True while this control owns the gesture.
 * @return Preferred native cursor, or AUTO outside the interactive area.
 */
CursorKind SpinBox::GetDefaultCursorKindAt(SkPoint position, bool captured) const noexcept {
    const bool actionable =
        captured ? pressed_ != 0 : rail_->GetBounds().contains(position.x(), position.y());
    return actionable ? CursorKind::POINTER : CursorKind::AUTO;
}

/**
 * @brief Own only gestures whose primary press starts in the step buttons.
 * @param event Pointer input in composite coordinates.
 * @return True for a consumed arrow-button action.
 */
bool SpinBox::OnPointer(const PointerEvent& event) {
    if (event.type_ == PointerEvent::Type::SCROLL) {
        return false;
    }
    const auto button = HitButton(rail_->GetBounds(), event);
    if (event.type_ == PointerEvent::Type::DOWN) {
        pressed_ = button;
        armed_   = button != 0;
        if (armed_) {
            Invalidate();
        }
        return armed_;
    }
    if (!pressed_) {
        return false;
    }
    if (event.type_ == PointerEvent::Type::UP || event.type_ == PointerEvent::Type::CANCEL) {
        const auto pressed = std::exchange(pressed_, 0);
        armed_             = false;
        Invalidate();
        if (event.type_ == PointerEvent::Type::UP && button == pressed) {
            Step(pressed);
        }
    } else if ((button == pressed_) != armed_) {
        armed_ = button == pressed_;
        Invalidate();
    }
    return true;
}

/**
 * @brief Direct passive rail presses to the same editor used by keyboard traversal.
 * @return Borrowed internal text editor.
 */
Element* SpinBox::GetPointerFocusTarget() noexcept {
    return editor_.get();
}

}
