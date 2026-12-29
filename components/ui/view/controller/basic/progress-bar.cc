/**
 * @file progress-bar.cc
 * @brief Paints a horizontal progress track and normalized fill.
 */

#include "progress-bar.h"
#include "../../../renderer/control-relief.h"

#include "../../attr/attributes.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRRect.h"

#include <algorithm>
#include <cmath>

namespace XOS::UI {
namespace {

/**
 * @brief Declarative property names.
 */
constexpr char kValueAttribute[]         = "value";
constexpr char kTrackHeightAttribute[]   = "track-height";
constexpr char kProgressColorAttribute[] = "progress-color";
constexpr char kTrackColorAttribute[]    = "track-color";

/**
 * @brief Event names used to route actions through the view tree.
 */
constexpr char kValueChangedEvent[] = "value-changed";

}

/**
 * @brief Create an indicator with no continuous frame work.
 */
ProgressBar::ProgressBar() : Element(true, false) {
}

/**
 * @brief Validate and apply progress number and color properties.
 * @param name Declarative attribute name.
 * @param value Borrowed property value.
 * @return True if the property was accepted.
 */
bool ProgressBar::SetAttribute(std::string_view name, std::string_view value) {
    if (name == "raised") {
        const auto enabled = Detail::ParseBoolean(value);
        if (!enabled) {
            return false;
        }
        if (*enabled != relief_) {
            relief_ = *enabled;
            InvalidateAppearance();
        }
        return true;
    }
    if (name == kValueAttribute) {
        if (const auto number = Detail::ParseNumber(value);
            number && *number >= 0 && *number <= 1) {
            SetValue(*number);
            return true;
        }
        return false;
    }
    if (name == kTrackHeightAttribute) {
        const auto height = Detail::ParseNumber(value);
        if (!height || *height <= 0) {
            return false;
        }
        if (track_height_ != *height) {
            track_height_ = *height;
            Invalidate();
        }
        return true;
    }
    if (name == kProgressColorAttribute || name == kTrackColorAttribute) {
        if (const auto color = Detail::ParseColor(value)) {
            auto& current = name == kProgressColorAttribute ? progress_ : track_;
            if (current == *color) {
                return true;
            }
            current = *color;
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
void ProgressBar::SetValue(float value) {
    if (std::isfinite(value)) {
        const auto next = std::clamp(value, 0.f, 1.f);
        if (next != value_) {
            value_ = next;
            Invalidate();
            OnValueChanged(next);
        }
    }
}

/**
 * @brief Deliver a notification after the progress value has been committed.
 * @param value Current normalized fraction.
 */
void ProgressBar::OnValueChanged(float value) {
    if (HasEventSubscriber(kValueChangedEvent)) {
        static_cast<void>(EmitEvent(kValueChangedEvent, value));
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
    if (bounds.isEmpty()) {
        return;
    }
    SkPaint paint;
    paint.setAntiAlias(true);
    const auto height = std::min(track_height_, bounds.height());
    const auto top    = bounds.centerY() - height / 2;
    const auto track  = SkRRect::MakeRectXY(
        SkRect::MakeXYWH(bounds.left(), top, bounds.width(), height), height / 2, height / 2);
    const bool completelyFilled = value_ == 1 && SkColorGetA(progress_) == 255;
    paint.setColor(completelyFilled ? progress_ : track_);
    canvas.drawRRect(track, paint);
    if (value_ > 0 && !completelyFilled) {
        paint.setColor(progress_);
        const auto filled = bounds.width() * value_;
        const auto start =
            GetWritingDirection() == YGDirectionRTL ? bounds.right() - filled : bounds.left();
        SkAutoCanvasRestore restore(&canvas, true);
        const auto          fill = SkRect::MakeXYWH(start, top, filled, height);
        if (HasRelief()) {
            /*
             * Grow the end cap continuously, including fractions shorter than
             * one track diameter. Keep very short fills inside the track.
             */
            if (filled < height) {
                canvas.clipRRect(track, true);
            }
            canvas.drawRoundRect(fill, std::min(filled, height) * .5f, height * .5f, paint);
        } else {
            /*
             * Even a sub-pixel fraction stays inside the original track.
             */
            canvas.clipRect(fill, true);
            canvas.drawRRect(track, paint);
        }
    }
    if (HasRelief() && IsEnabled() && height >= 8) {
        Detail::ControlRelief(canvas, track, true);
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
