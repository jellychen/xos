/**
 * @file scroll-bar.cc
 * @brief Implements proportional scrollbar geometry and captured dragging.
 */

#include "scroll-bar.h"

#include "../../attr/attributes.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace XOS::UI {

/**
 * @brief Apply a scrollbar-specific color or metric.
 * @param name Declarative property.
 * @param value Attribute token.
 * @return True for a valid property.
 */
bool ScrollBar::SetAttribute(std::string_view name, std::string_view value) {
    if (name == "thumb-color" || name == "track-color") {
        if (const auto color = Detail::ParseColor(value)) {
            (name == "thumb-color" ? thumb_color_ : track_color_) = *color;
            Invalidate();
            return true;
        }
        return false;
    }
    if (name == "content-size" || name == "viewport-size" || name == "offset") {
        if (const auto number = Detail::ParseNumber(value); number && *number >= 0) {
            SetMetrics(
                name == "content-size" ? *number : content_,
                name == "viewport-size" ? *number : viewport_,
                name == "offset" ? *number : offset_);
            return true;
        }
        return false;
    }
    return Element::SetAttribute(name, value);
}

/**
 * @brief Set the ratio and current thumb position from the scroll owner.
 * @param content Full content extent in logical pixels.
 * @param viewport Visible logical extent.
 * @param offset Scroll position within content.
 */
void ScrollBar::SetMetrics(double content, double viewport, double offset) noexcept {
    if (!std::isfinite(content) || !std::isfinite(viewport) || !std::isfinite(offset)) {
        return;
    }
    content  = std::max(0.0, content);
    viewport = std::max(0.0, viewport);
    offset   = std::clamp(offset, 0.0, std::max(0.0, content - viewport));
    if (content_ != content || viewport_ != viewport || offset_ != offset) {
        content_  = content;
        viewport_ = viewport;
        offset_   = offset;
        if (content_ <= viewport_) {
            dragging_ = false;
        }
        Invalidate();
    }
}

/**
 * @brief Replace the scrollbar's user event receiver.
 * @param callback New receiver or empty.
 */
void ScrollBar::SetOnScroll(std::function<void(double)> callback) {
    changed_ =
        callback ? std::make_shared<std::function<void(double)>>(std::move(callback)) : nullptr;
}

/**
 * @brief Give a standalone scrollbar a usable default size.
 * @return Intrinsic logical size.
 */
SkSize ScrollBar::MeasureContent() const noexcept {
    return SkSize::Make(12, 80);
}

/**
 * @brief Calculate a proportional thumb with a usable minimum grab size.
 * @param bounds Local logical track.
 * @return Current thumb geometry.
 */
SkRect ScrollBar::GetThumb(const SkRect& bounds) const noexcept {
    if (content_ <= viewport_ || viewport_ <= 0 || bounds.isEmpty()) {
        return SkRect::MakeEmpty();
    }
    const float height = std::clamp(
        static_cast<float>(bounds.height() * viewport_ / content_),
        std::min(18.f, bounds.height()),
        bounds.height());
    const auto y =
        static_cast<float>((bounds.height() - height) * offset_ / (content_ - viewport_));
    return SkRect::MakeXYWH(1, y, std::max(0.f, bounds.width() - 2), height);
}

/**
 * @brief Draw the scroll thumb only when some content is outside the viewport.
 * @param canvas Borrowed Skia canvas.
 * @param bounds Logical track bounds.
 */
void ScrollBar::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    const auto thumb = GetThumb(bounds);
    if (!thumb.isEmpty()) {
        SkPaint paint;
        paint.setAntiAlias(true);
        paint.setColor(track_color_);
        canvas.drawRoundRect(bounds, 4, 4, paint);
        paint.setColor(thumb_color_);
        canvas.drawRoundRect(thumb, 4, 4, paint);
    }
}

/**
 * @brief Convert the pointer drag into an offset in the original scroll range.
 * @param event Element-local pointer event.
 * @return True for a captured scrollbar gesture.
 */
bool ScrollBar::OnPointer(const PointerEvent& event) {
    const auto bounds = SkRect::MakeWH(GetBounds().width(), GetBounds().height());
    const auto thumb  = GetThumb(bounds);
    if (thumb.isEmpty() || event.type_ == PointerEvent::Type::SCROLL) {
        return false;
    }
    if (event.type_ == PointerEvent::Type::DOWN) {
        dragging_ = true;
        grab_ = thumb.contains(event.x_, event.y_) ? (event.y_ - thumb.top()) / thumb.height() : 0.5f;
    }
    if (!dragging_) {
        return false;
    }
    if (event.type_ == PointerEvent::Type::CANCEL || event.type_ == PointerEvent::Type::UP) {
        dragging_ = false;
        if (event.type_ == PointerEvent::Type::CANCEL) {
            return true;
        }
    }
    const auto travel = bounds.height() - thumb.height();
    if (travel > 0) {
        const auto fraction = std::clamp((event.y_ - grab_ * thumb.height()) / travel, 0.f, 1.f);
        const auto offset   = fraction * (content_ - viewport_);
        if (offset != offset_) {
            SetMetrics(content_, viewport_, offset);
            if (auto callback = changed_; EmitEvent("scroll-changed", fraction) && callback) {
                (*callback)(offset);
            }
        }
    }
    return true;
}

}
