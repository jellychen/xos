/**
 * @file progress-bar.cc
 * @brief Paints a horizontal progress track and normalized fill.
 */

#include "progress-bar.h"

#include "../../attr/attributes.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"

#include <algorithm>
#include <cmath>

namespace XOS::UI {

/**
 * @brief Validate and apply progress number and color properties.
 * @param name Declarative attribute name.
 * @param value Borrowed property value.
 * @return True if the property was accepted.
 */
bool ProgressBar::SetAttribute(std::string_view name, std::string_view value) {
    if (name == "value") {
        if (const auto number = Detail::ParseNumber(value);
            number && *number >= 0 && *number <= 1) {
            SetValue(*number);
            return true;
        }
        return false;
    }
    if (name == "progress-color" || name == "track-color") {
        if (const auto color = Detail::ParseColor(value)) {
            (name == "progress-color" ? progress_ : track_) = *color;
            Invalidate();
            return true;
        }
        return false;
    }
    return Element::SetAttribute(name, value);
}

/**
 * @brief Update normalized progression and request drawing if it changed.
 * @param value Finite value to clamp to the valid range.
 */
void ProgressBar::SetValue(float value) noexcept {
    if (std::isfinite(value)) {
        const auto next = std::clamp(value, 0.f, 1.f);
        if (next != value_) {
            value_ = next;
            Invalidate();
        }
    }
}

/**
 * @brief Return the current normalized progress.
 * @return Fraction in the interval from zero to one.
 */
float ProgressBar::GetValue() const noexcept {
    return value_;
}

/**
 * @brief Provide a usable layout size for unstyled bars.
 * @return Default logical content dimensions.
 */
SkSize ProgressBar::MeasureContent() const noexcept {
    return SkSize::Make(120, 18);
}

/**
 * @brief Draw the unfilled track followed by the completed segment.
 * @param canvas Borrowed Skia canvas.
 * @param bounds Logical progress view bounds.
 */
void ProgressBar::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    SkPaint paint;
    paint.setAntiAlias(true);
    paint.setColor(track_);
    const auto height = std::min(6.f, bounds.height());
    const auto top    = bounds.centerY() - height / 2;
    canvas.drawRoundRect(SkRect::MakeXYWH(bounds.left(), top, bounds.width(), height), 3, 3, paint);
    if (value_ > 0) {
        paint.setColor(progress_);
        canvas.drawRoundRect(
            SkRect::MakeXYWH(bounds.left(), top, bounds.width() * value_, height), 3, 3, paint);
    }
}

/**
 * @brief Return the themed control accent.
 * @return Progress fill color.
 */
SkColor ProgressBar::GetProgressColor() const noexcept {
    return progress_;
}

}
