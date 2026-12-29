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
#include <chrono>
#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief Declarative property names.
 */
constexpr char kThumbColorAttribute[]       = "thumb-color";
constexpr char kTrackColorAttribute[]       = "track-color";
constexpr char kThumbHoverColorAttribute[]  = "thumb-hover-color";
constexpr char kThumbDragColorAttribute[]   = "thumb-drag-color";
constexpr char kThumbScrollColorAttribute[] = "thumb-scroll-color";
constexpr auto kScrollHold                  = std::chrono::milliseconds(460);
constexpr auto kScrollFade                  = std::chrono::milliseconds(170);
constexpr char kContentSizeAttribute[]      = "content-size";
constexpr char kViewportSizeAttribute[]     = "viewport-size";
constexpr char kOffsetAttribute[]           = "offset";

/**
 * @brief Text, formats and tokens used by this implementation.
 */
constexpr char kInherit[] = "inherit";

/**
 * @brief Event names used to route actions through the view tree.
 */
constexpr char kScrollChangedEvent[] = "scroll-changed";

}

/**
 * @brief Keep the desktop arrow over the scrollbar, including inside text surfaces.
 * @return Arrow cursor.
 */
CursorKind ScrollBar::GetDefaultCursorKind() const noexcept {
    return CursorKind::ARROW;
}

/**
 * @brief Keep the same pointer while the scrollbar owns a drag.
 * @param position Unused pointer position in local logical pixels.
 * @param captured Whether the scrollbar owns the pointer.
 * @return Arrow cursor.
 */
CursorKind ScrollBar::GetDefaultCursorKindAt(SkPoint position, bool captured) const noexcept {
    static_cast<void>(position);
    static_cast<void>(captured);
    return CursorKind::ARROW;
}

/**
 * @brief Apply a scrollbar-specific color or metric.
 * @param name Declarative property.
 * @param value Attribute token.
 * @return True for a valid property.
 */
bool ScrollBar::SetAttribute(std::string_view name, std::string_view value) {
    if (name == "hover-only") {
        if (const auto enabled = Detail::ParseBoolean(value)) {
            hover_only_ = *enabled;
            Invalidate();
            return true;
        }
        return false;
    }
    if (name == kThumbColorAttribute || name == kTrackColorAttribute) {
        if (const auto color = Detail::ParseColor(value)) {
            auto& current = name == kThumbColorAttribute ? thumb_color_ : track_color_;
            if (current == *color) {
                return true;
            }
            current = *color;
            Invalidate();
            return true;
        }
        return false;
    }
    if (name == kThumbHoverColorAttribute || name == kThumbDragColorAttribute ||
        name == kThumbScrollColorAttribute) {
        const auto color = Detail::ParseColor(value);
        if (!color && value != kInherit) {
            return false;
        }
        auto& target = name == kThumbHoverColorAttribute  ? thumb_hover_color_
                       : name == kThumbDragColorAttribute ? thumb_drag_color_
                                                          : thumb_scroll_color_;
        if (target != color) {
            target = color;
            Invalidate();
        }
        return true;
    }
    if (name == kContentSizeAttribute || name == kViewportSizeAttribute ||
        name == kOffsetAttribute) {
        if (const auto number = Detail::ParseNumber(value); number && *number >= 0) {
            SetMetrics(
                name == kContentSizeAttribute ? *number : content_,
                name == kViewportSizeAttribute ? *number : viewport_,
                name == kOffsetAttribute ? *number : offset_);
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
        if (thumb_scroll_color_ && content > viewport && content_ > viewport_ &&
            offset != offset_) {
            scroll_weight_ = 1;
            fade_start_    = Window::Clock::now() + kScrollHold;
            SetFrameUpdatesEnabled(true);
        }
        const bool roleChanged =
            HasAccessibilityLabel() && (content_ > viewport_) != (content > viewport);
        if (roleChanged && content <= viewport) {
            InvalidateAccessibilityTree();
        }
        content_  = content;
        viewport_ = viewport;
        offset_   = offset;
        if (roleChanged && content > viewport) {
            InvalidateAccessibilityTree();
        }
        if (content_ <= viewport_) {
            dragging_      = false;
            thumb_hovered_ = false;
            scroll_weight_ = 0;
            SetFrameUpdatesEnabled(false);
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

namespace Detail {

/**
 * @brief Map large content to a small, draggable thumb on an element-local track.
 * @param track Local scrollbar bounds.
 * @param content Full content extent in logical pixels.
 * @param viewport Visible logical extent.
 * @param offset Current scroll position.
 * @return Current thumb geometry, or empty when nothing overflows.
 */
SkRect
GetScrollThumb(const SkRect& track, double content, double viewport, double offset) noexcept {
    if (content <= viewport || viewport <= 0 || track.isEmpty()) {
        return SkRect::MakeEmpty();
    }
    const auto height = std::clamp(
        static_cast<float>(track.height() * viewport / content),
        std::min(18.f, track.height()),
        track.height());
    const auto position = std::clamp(offset / (content - viewport), 0.0, 1.0);
    const auto y        = static_cast<float>((track.height() - height) * position);
    return SkRect::MakeXYWH(
        track.left() + 1, track.top() + y, std::max(0.f, track.width() - 2), height);
}

/**
 * @brief Resolve a normalized track position without rounding the document offset.
 * @param track Local track bounds.
 * @param thumb Local thumb bounds.
 * @param y Pointer ordinate in local logical pixels.
 * @param grab Fractional position within the thumb held by the pointer.
 * @return Position in the scroll range, or no value if there is no travel.
 */
std::optional<double>
GetScrollFraction(const SkRect& track, const SkRect& thumb, float y, float grab) noexcept {
    const auto travel = track.height() - thumb.height();
    if (thumb.isEmpty() || travel <= 0 || !std::isfinite(y)) {
        return std::nullopt;
    }
    return std::clamp((y - track.top() - grab * thumb.height()) / double(travel), 0.0, 1.0);
}

/**
 * @brief Draw the same rounded track and thumb for standalone and embedded scrollbars.
 * @param canvas Borrowed local destination.
 * @param track Local track bounds.
 * @param thumb Local thumb bounds.
 * @param trackColor Track background.
 * @param thumbColor Thumb fill.
 */
void PaintScrollThumb(
    SkCanvas&     canvas,
    const SkRect& track,
    const SkRect& thumb,
    SkColor       trackColor,
    SkColor       thumbColor) {
    if (thumb.isEmpty()) {
        return;
    }
    SkPaint paint;
    paint.setAntiAlias(true);
    if (SkColorGetA(trackColor) != 0) {
        paint.setColor(trackColor);
        canvas.drawRoundRect(track, 4, 4, paint);
    }
    paint.setColor(thumbColor);

    /*
     * Overlay artwork is slim; the hit-test thumb keeps its original full track width.
     */
    const auto paintedThumb = SkColorGetA(trackColor) == 0
                                  ? thumb.makeInset(std::min(2.f, thumb.width() * .25f), 0)
                                  : thumb;
    const auto radius       = std::min(4.f, paintedThumb.width() / 2);
    canvas.drawRoundRect(paintedThumb, radius, radius, paint);
}

}

/**
 * @brief Sleep until the last scroll hold expires, then fade only the thumb.
 * @param timestamp Current display time.
 * @return True while fading.
 */
bool ScrollBar::OnFrame(Window::Clock::time_point timestamp) {
    if (timestamp < fade_start_) {
        InvalidateAt(fade_start_);
        return false;
    }
    const auto elapsed = std::chrono::duration<float, std::milli>(timestamp - fade_start_).count();
    scroll_weight_     = GetWindowAppearance().reduced_motion_
                             ? 0.f
                             : std::max(0.f, 1.f - elapsed / kScrollFade.count());
    SetFrameUpdatesEnabled(scroll_weight_ > 0);
    Invalidate();
    return scroll_weight_ > 0;
}

/**
 * @brief Draw the thumb only when some content is outside the viewport.
 * @param canvas Borrowed Skia canvas.
 * @param bounds Local track bounds.
 */
void ScrollBar::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    const auto thumb  = Detail::GetScrollThumb(bounds, content_, viewport_, offset_);
    const bool active = dragging_ || GetState() == ElementState::PRESSED;
    if (hover_only_ && !active) {
        const auto* viewport = GetParent() ? GetParent() : this;
        if (!viewport->GetStates().Has(ElementState::HOVER)) {
            return;
        }
    }
    const auto hover = thumb_hovered_ || active || GetState() == ElementState::HOVER
                           ? thumb_hover_color_
                           : std::nullopt;
    const auto color = active && thumb_drag_color_ ? thumb_drag_color_ : hover;
    auto       fill  = color.value_or(thumb_color_);
    if (thumb_scroll_color_ && !color && scroll_weight_ > 0) {
        const auto active = *thumb_scroll_color_;
        const auto mix    = [weight = scroll_weight_](int from, int to) {
            return static_cast<unsigned>(std::lround(from + weight * (to - from)));
        };
        fill = SkColorSetARGB(
            mix(SkColorGetA(fill), SkColorGetA(active)),
            mix(SkColorGetR(fill), SkColorGetR(active)),
            mix(SkColorGetG(fill), SkColorGetG(active)),
            mix(SkColorGetB(fill), SkColorGetB(active)));
    }
    if (!IsEnabled()) {
        fill = SkColorSetA(thumb_color_, SkColorGetA(thumb_color_) / 2);
    }
    Detail::PaintScrollThumb(canvas, bounds, thumb, track_color_, fill);
}

/**
 * @brief Convert the pointer drag into an offset in the original scroll range.
 * @param event Element-local pointer event.
 * @return True for a captured scrollbar gesture.
 */
bool ScrollBar::OnPointer(const PointerEvent& event) {
    const auto bounds = SkRect::MakeWH(GetBounds().width(), GetBounds().height());
    const auto thumb  = Detail::GetScrollThumb(bounds, content_, viewport_, offset_);
    if (thumb.isEmpty() || event.type_ == PointerEvent::Type::SCROLL ||
        event.type_ == PointerEvent::Type::CONTEXT_MENU) {
        return false;
    }
    const bool interactiveStyle = thumb_hover_color_.has_value() || thumb_drag_color_.has_value();
    const bool hovered =
        event.type_ != PointerEvent::Type::CANCEL && bounds.contains(event.x_, event.y_);
    if (std::exchange(thumb_hovered_, hovered) != hovered && interactiveStyle) {
        Invalidate();
    }
    if (event.type_ == PointerEvent::Type::DOWN) {
        dragging_ = true;
        grab_ =
            thumb.contains(event.x_, event.y_) ? (event.y_ - thumb.top()) / thumb.height() : 0.5f;
        if (interactiveStyle) {
            Invalidate();
        }
    }
    if (!dragging_) {
        return false;
    }
    if (event.type_ == PointerEvent::Type::CANCEL || event.type_ == PointerEvent::Type::UP) {
        dragging_ = false;
        if (interactiveStyle) {
            Invalidate();
        }
        if (event.type_ == PointerEvent::Type::CANCEL) {
            return true;
        }
    }
    if (const auto fraction = Detail::GetScrollFraction(bounds, thumb, event.y_, grab_)) {
        ApplyScrollFraction(*fraction);
    }
    return true;
}

/**
 * @brief Apply a value change requested by assistive technology.
 * @param fraction Fraction for accessible range value.
 * @return True if the change to accessible range value was accepted.
 */
bool ScrollBar::SetAccessibleRangeValue(double fraction) {
    if (content_ <= viewport_) {
        return false;
    }
    ApplyScrollFraction(fraction);
    return true;
}

/**
 * @brief Convert a normalized thumb position to a scroll offset.
 * @param fraction Fraction.
 */
void ScrollBar::ApplyScrollFraction(double fraction) {
    const auto offset = fraction * (content_ - viewport_);
    if (offset == offset_) {
        return;
    }
    SetMetrics(content_, viewport_, offset);
    if (auto callback = changed_;
        EmitEvent(kScrollChangedEvent, static_cast<float>(fraction)) && callback) {
        (*callback)(offset);
    }
}

/**
 * @brief Restore the idle thumb after the pointer exits the track.
 */
void ScrollBar::OnPointerLeave() noexcept {
    if (std::exchange(thumb_hovered_, false) && thumb_hover_color_) {
        Invalidate();
    }
}

}
