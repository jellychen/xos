/**
 * @file label.cc
 * @brief Implements Skia text glyph painting and Yoga text measurement.
 */

#include "label.h"

#include "attr/attributes.h"
#include "renderer/text/text-layout.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkString.h"
#include "include/core/SkTypeface.h"
#include "modules/skparagraph/include/FontCollection.h"
#include "modules/skparagraph/include/Paragraph.h"
#include "modules/skparagraph/include/ParagraphBuilder.h"
#include "modules/skunicode/include/SkUnicode.h"

#include <cmath>

namespace XOS::UI {
namespace {

/**
 * @brief Declarative property names.
 */
constexpr char kTextAttribute[]              = "text";
constexpr char kWrapAttribute[]              = "wrap";
constexpr char kTextOverflowAttribute[]      = "text-overflow";
constexpr char kTextColorAttribute[]         = "text-color";
constexpr char kDisabledTextColorAttribute[] = "disabled-text-color";
constexpr char kFontSizeAttribute[]          = "font-size";
constexpr char kTextAlignAttribute[]         = "text-align";

/**
 * @brief Text, formats and tokens used by this implementation.
 */
constexpr char kClip[]         = "clip";
constexpr char kEllipsis[]     = "ellipsis";
constexpr char kLeftText[]     = "left";
constexpr char kCenter[]       = "center";
constexpr char kRightText[]    = "right";
constexpr char kAuto[]         = "auto";
constexpr char kEllipsisText[] = "\u2026";

/**
 * @brief Large shaping width used for a single unwrapped line.
 */
constexpr float kNaturalTextWidth = 1048576.f;

}

/**
 * @brief Initialize the text and native desktop font.
 * @param text Initial UTF-8 label.
 */
Label::Label(std::string_view text) : text_(text) {
    font_.setSize(13);
}

/**
 * @brief Release the cached paragraph and text style.
 */
Label::~Label() = default;

/**
 * @brief Apply a label-specific property or delegate to the base view.
 * @param name Property identifier.
 * @param value UTF-8 value to parse.
 * @return True if the property was accepted.
 */
bool Label::SetAttribute(std::string_view name, std::string_view value) {
    if (const auto applied = Detail::SetTextAppearance(appearance_, name, value)) {
        if (*applied) {
            paragraph_.reset();
            InvalidateMeasurement();
        }
        return *applied;
    }
    if (name == kTextAttribute) {
        SetText(value);
        return true;
    }
    if (name == kWrapAttribute) {
        const auto wrap = Detail::ParseBoolean(value);
        if (!wrap) {
            return false;
        }
        if (wrap_ != *wrap) {
            wrap_ = *wrap;
            paragraph_.reset();
            InvalidateMeasurement();
        }
        return true;
    }
    if (name == kTextOverflowAttribute) {
        if (value != kClip && value != kEllipsis) {
            return false;
        }
        SetTextEllipsis(value == kEllipsis);
        return true;
    }
    if (name == kTextColorAttribute || name == kDisabledTextColorAttribute) {
        if (auto color = Detail::ParseColor(value)) {
            if (name == kTextColorAttribute) {
                SetTextColor(*color);
            } else {
                disabled_text_color_ = *color;
                Invalidate();
            }
            return true;
        }
        return false;
    }
    if (name == kFontSizeAttribute) {
        const auto size = Detail::ParseNumber(value);
        return size && SetFontSize(*size);
    }
    if (name == kTextAlignAttribute) {
        if (value == kLeftText) {
            alignment_ = Alignment::LEFT;
        } else if (value == kCenter) {
            alignment_ = Alignment::CENTER;
        } else if (value == kRightText) {
            alignment_ = Alignment::RIGHT;
        } else if (value == kAuto) {
            alignment_ = Alignment::AUTOMATIC;
        } else {
            return false;
        }
        paragraph_.reset();
        Invalidate();
        return true;
    }
    return Element::SetAttribute(name, value);
}

/**
 * @brief Store updated text and invalidate Yoga measurement.
 * @param text UTF-8 text to copy.
 */
void Label::SetText(std::string_view text) {
    if (text_ != text) {
        text_ = text;
        paragraph_.reset();
        InvalidateMeasurement();
        InvalidateAccessibilityTree();
    }
}

/**
 * @brief Return the current text for display or accessibility consumers.
 * @return Borrowed UTF-8 run.
 */
std::string_view Label::GetText() const noexcept {
    return text_;
}

/**
 * @brief Paint and measure with the supplied font.
 * @param font New Skia font.
 */
void Label::SetFont(const SkFont& font) {
    font_ = font;
    paragraph_.reset();
    InvalidateMeasurement();
}

/**
 * @brief Update the font's size and invalidate shaped text only when it changes.
 * @param size Positive finite size in logical pixels.
 * @return True when the size was accepted.
 */
bool Label::SetFontSize(float size) {
    if (!std::isfinite(size) || size <= 0) {
        return false;
    }
    if (size != font_.getSize()) {
        auto font = font_;
        font.setSize(size);
        SetFont(font);
    }
    return true;
}

/**
 * @brief Read the font size used by text layout.
 * @return Logical pixels before device scaling.
 */
float Label::GetFontSize() const noexcept {
    return font_.getSize();
}

/**
 * @brief Request a repaint in the new text color.
 * @param color New glyph color.
 */
void Label::SetTextColor(SkColor color) noexcept {
    if (text_color_ != color) {
        text_color_ = color;
        paragraph_.reset();
        Invalidate();
    }
}

/**
 * @brief Rebuild the single-line display policy on the next paint.
 * @param enabled True to indicate truncated content with an ellipsis.
 */
void Label::SetTextEllipsis(bool enabled) noexcept {
    if (text_ellipsis_ != enabled) {
        text_ellipsis_ = enabled;
        paragraph_.reset();
        Invalidate();
    }
}

/**
 * @brief Measure the full glyph advance and line height.
 * @return Logical intrinsic size.
 */
SkSize Label::MeasureContent() const {
    EnsureParagraph(kNaturalTextWidth);
    if (!paragraph_) {
        return SkSize::Make(0, font_.getSize());
    }
    return SkSize::Make(paragraph_->getLongestLine(), paragraph_->getHeight());
}

/**
 * @brief Measure wrapped text within the width offered by its Yoga parent.
 * @param width Optional line width in logical pixels.
 * @return Intrinsic width and height at the selected constraint.
 */
SkSize Label::MeasureContentForWidth(std::optional<float> width) const {
    if (!wrap_ || !width) {
        return MeasureContent();
    }
    EnsureParagraph(std::max(1.f, *width));
    if (!paragraph_) {
        return SkSize::Make(0, font_.getSize());
    }
    return SkSize::Make(paragraph_->getLongestLine(), paragraph_->getHeight());
}

/**
 * @brief Draw the default leading-aligned label.
 * @param canvas Borrowed local canvas.
 * @param bounds Element-local bounds.
 */
void Label::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    DrawText(canvas, bounds, false);
}

/**
 * @brief Draw text using a baseline aligned by the font ascent and descent.
 * @param canvas Borrowed Skia canvas.
 * @param bounds Logical content rectangle.
 * @param centerHorizontally True to center the text advance.
 */
void Label::DrawText(SkCanvas& canvas, const SkRect& bounds, bool centerHorizontally) const {
    if (bounds.isEmpty()) {
        return;
    }
    EnsureParagraph(wrap_ || text_ellipsis_ ? std::max(1.f, bounds.width()) : kNaturalTextWidth);
    if (!paragraph_) {
        return;
    }
    const auto width = paragraph_->getLongestLine();
    auto       x     = bounds.left();
    if (alignment_ == Alignment::RIGHT ||
        (alignment_ == Alignment::AUTOMATIC && !wrap_ && !centerHorizontally &&
         paragraph_direction_ == YGDirectionRTL)) {
        x = bounds.right() - width;
    } else if (
        alignment_ == Alignment::CENTER ||
        (alignment_ == Alignment::AUTOMATIC && centerHorizontally)) {
        x = bounds.centerX() - width / 2;
    }
    paragraph_->paint(
        &canvas, x, std::max(bounds.top(), bounds.centerY() - paragraph_->getHeight() / 2));
}

/**
 * @brief Reuse shaped text across width changes and rebuild it on content or style edits.
 * @param width Logical line width.
 */
void Label::EnsureParagraph(float width) const {
    const auto direction = GetWritingDirection();
    const auto color     = IsEnabled() ? text_color_ : disabled_text_color_.value_or(text_color_);
    if (paragraph_direction_ != direction || paragraph_color_ != color) {
        paragraph_.reset();
        paragraph_direction_ = direction;
        paragraph_color_     = color;
    }
    if (paragraph_) {
        if (paragraph_width_ != width) {
            paragraph_->layout(width);
            paragraph_width_ = width;
        }
        return;
    }
    if (text_.empty()) {
        return;
    }
    skia::textlayout::TextStyle textStyle;
    textStyle.setFontSize(font_.getSize());
    textStyle.setColor(color);
    if (auto face = font_.refTypeface()) {
        textStyle.setTypeface(face);
    }
    Detail::ApplyTextAppearance(textStyle, appearance_.get());
    skia::textlayout::ParagraphStyle style;
    style.setTextStyle(textStyle);
    const bool rtl = direction == YGDirectionRTL;
    style.setTextDirection(
        rtl ? skia::textlayout::TextDirection::kRtl : skia::textlayout::TextDirection::kLtr);
    style.setTextAlign(
        rtl && wrap_ && alignment_ == Alignment::AUTOMATIC ? skia::textlayout::TextAlign::kRight
                                                           : skia::textlayout::TextAlign::kLeft);
    if (!wrap_) {
        style.setMaxLines(1);
        if (text_ellipsis_) {
            style.setEllipsis(SkString(kEllipsisText));
        }
    }
    auto builder = skia::textlayout::ParagraphBuilder::make(
        style, Detail::GetTextFonts(), Detail::GetTextUnicode());
    if (builder) {
        builder->addText(text_.data(), text_.size());
        paragraph_ = builder->Build();
        paragraph_->layout(width);
        paragraph_width_ = width;
    }
}

/**
 * @brief Identify Label to native accessibility clients.
 * @return The semantic role for this control.
 */
AccessibilityRole Label::GetAccessibilityRole() const noexcept {
    return AccessibilityRole::LABEL;
}

/**
 * @brief Describe the control using its current displayed text or state.
 * @param node Snapshot receiving the exposed values.
 */
void Label::DescribeAccessibility(AccessibilityNode& node) const {
    node.value_ = std::string(GetText());
}

}
