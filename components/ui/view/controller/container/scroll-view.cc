/**
 * @file scroll-view.cc
 * @brief Implements Yoga overflow measurement and scroll coordinate translation.
 */

#include "scroll-view.h"

#include "../../attr/attributes.h"
#include "../basic/scroll-bar.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief Declarative property names.
 */
constexpr char kSmoothScrollingAttribute[] = "smooth-scrolling";
constexpr char kScrollbarAttribute[]       = "scrollbar";
constexpr char kScrollYAttribute[]         = "scroll-y";

/**
 * @brief Text, formats and tokens used by this implementation.
 */
constexpr char kScrollbarPrefix[] = "scrollbar-";

/**
 * @brief Event names used to route actions through the view tree.
 */
constexpr char kScrollChangedEvent[] = "scroll-changed";

}

/**
 * @brief Set up vertical overflow, the overlay scrollbar and the display-frame hook.
 */
ScrollView::ScrollView() : scrollbar_(std::make_shared<ScrollBar>()) {
    EditLayout([](YGNodeRef node) {
        YGNodeStyleSetFlexDirection(node, YGFlexDirectionColumn);
        YGNodeStyleSetOverflow(node, YGOverflowScroll);
    });
    scrollbar_->EditLayout([](YGNodeRef node) {
        YGNodeStyleSetPositionType(node, YGPositionTypeAbsolute);
        YGNodeStyleSetPosition(node, YGEdgeRight, 0);
        YGNodeStyleSetPosition(node, YGEdgeTop, 0);
        YGNodeStyleSetPosition(node, YGEdgeBottom, 0);
        YGNodeStyleSetWidth(node, 12);
    });
    scrollbar_->SetOnScroll([this](double offset) { ScrollTo(static_cast<float>(offset)); });
    ElementGroup::InsertChild(0, scrollbar_);
}

/**
 * @brief Break the scrollbar callback's borrowed reference to the container.
 */
ScrollView::~ScrollView() {
    scrollbar_->SetOnScroll({});
}

/**
 * @brief Read a declarative scroll position or delegate other attributes.
 * @param name Declarative property.
 * @param value Attribute token.
 * @return True when accepted.
 */
bool ScrollView::SetAttribute(std::string_view name, std::string_view value) {
    if (name == kSmoothScrollingAttribute) {
        if (const auto enabled = Detail::ParseBoolean(value)) {
            SetSmoothScrolling(*enabled);
            return true;
        }
        return false;
    }
    if (name == kScrollbarAttribute) {
        if (auto visible = Detail::ParseBoolean(value)) {
            show_scrollbar_ = *visible;
            scrollbar_->SetVisible(show_scrollbar_ && maximum_ > 0);
            return true;
        }
        return false;
    }
    if (name.starts_with(kScrollbarPrefix)) {
        return scrollbar_->SetAttribute(name.substr(10), value);
    }
    if (name == kScrollYAttribute) {
        if (const auto position = Detail::ParseNumber(value); position && *position >= 0) {
            ScrollTo(*position);
            return true;
        }
        return false;
    }
    return ElementGroup::SetAttribute(name, value);
}

/**
 * @brief Place scroll content behind the pinned scrollbar in paint order.
 * @param index Desired insertion position.
 * @param child Detached content.
 * @return True if attached.
 */
bool ScrollView::InsertChild(std::size_t index, std::shared_ptr<Element> child) {
    const auto children = GetChildren();
    return ElementGroup::InsertChild(
        std::min(index, children.empty() ? 0 : children.size() - 1), std::move(child));
}

/**
 * @brief Clamp the new position to the current viewport and invalidate changed pixels.
 * @param offset Requested logical scroll position.
 */
void ScrollView::ScrollTo(float offset) noexcept {
    scroll_motion_.Cancel();
    ApplyScrollOffset(offset);
}

/**
 * @brief Toggle smooth scrolling without changing the current offset.
 * @param enabled True for damped scrolling and native momentum.
 */
void ScrollView::SetSmoothScrolling(bool enabled) noexcept {
    scroll_motion_.SetEnabled(enabled);
}

/**
 * @brief Apply a scroll position and update the scrollbar when it changes.
 * @param offset Requested logical offset.
 */
void ScrollView::ApplyScrollOffset(float offset) noexcept {
    if (!std::isfinite(offset)) {
        return;
    }
    requested_         = std::max(0.f, offset);
    const auto clamped = std::min(requested_, maximum_);
    if (clamped != offset_) {
        offset_           = clamped;
        const auto height = GetBounds().height();
        scrollbar_->SetMetrics(maximum_ + height, height, offset_);
        QueueScrollNotification();
        Invalidate();
    }
}

/**
 * @brief Coalesce scroll notifications until the same frame that paints the new position.
 */
void ScrollView::QueueScrollNotification() noexcept {
    if (!scroll_notification_pending_ && HasEventSubscriber(kScrollChangedEvent)) {
        scroll_notification_pending_ = true;
        SetFrameUpdatesEnabled(true);
    }
}

/**
 * @brief Return the displayed scroll offset.
 * @return Logical distance from the top of the content.
 */
float ScrollView::GetScrollOffset() const noexcept {
    return offset_;
}

/**
 * @brief Recalculate the scroll range without overwriting a pre-layout request.
 */
void ScrollView::OnLayout() {
    float bottom = 0;
    for (const auto& child : GetChildren()) {
        if (child != scrollbar_) {
            bottom = std::max(bottom, child->GetBounds().bottom());
        }
    }
    maximum_           = std::max(0.f, bottom - GetBounds().height());
    const auto clamped = std::min(requested_, maximum_);
    if (offset_ != clamped) {
        offset_ = clamped;
        QueueScrollNotification();
    }
    const auto height = GetBounds().height();
    scrollbar_->SetVisible(show_scrollbar_ && maximum_ > 0);
    scrollbar_->SetMetrics(maximum_ + height, height, offset_);
}

/**
 * @brief Consume scroll input only when the viewport actually moves.
 * @param event Local pointer event.
 * @return True when this viewport consumed a scroll delta.
 */
bool ScrollView::OnPointer(const PointerEvent& event) {
    if (event.type_ != PointerEvent::Type::SCROLL) {
        if (event.type_ == PointerEvent::Type::DOWN || event.type_ == PointerEvent::Type::CANCEL) {
            scroll_motion_.Cancel();
        }
        return false;
    }
    const auto target = scroll_motion_.Handle(
        event, offset_, maximum_, HasDisplayClock(), Window::Clock::now(), GetBounds().height());
    if (!target) {
        return false;
    }
    ApplyScrollOffset(static_cast<float>(*target));
    if (scroll_motion_.IsActive()) {
        SetFrameUpdatesEnabled(true);
        Invalidate();
    }
    return true;
}

/**
 * @brief Discard the viewport's inertia and pending contact samples.
 */
void ScrollView::OnScrollCancelled() noexcept {
    scroll_motion_.Cancel();
}

/**
 * @brief Apply the current damped position, if any, before Skia paints the contents.
 * @param timestamp Current native frame time.
 * @return True while scrolling needs another tick.
 */
bool ScrollView::OnFrame(Window::Clock::time_point timestamp) {
    if (const auto offset = scroll_motion_.Advance(timestamp, maximum_)) {
        ApplyScrollOffset(static_cast<float>(*offset));
    }
    if (std::exchange(scroll_notification_pending_, false)) {
        static_cast<void>(EmitEvent(kScrollChangedEvent, maximum_ > 0 ? offset_ / maximum_ : 0.f));
    }
    if (scroll_notification_pending_) {
        /*
         * A listener can request another scroll while the current frame is being prepared.
         */
        InvalidateAt(timestamp);
    }
    const bool moving = scroll_motion_.IsActive();
    SetFrameUpdatesEnabled(moving || scroll_notification_pending_);
    return moving;
}

/**
 * @brief Apply scrolling equally to paint and pointer hit testing.
 * @param child Direct content or scrollbar.
 * @return Negative logical content displacement, or zero for the pinned scrollbar.
 */
SkPoint ScrollView::GetChildOffset(const Element& child) const noexcept {
    return SkPoint::Make(0, &child == scrollbar_.get() ? 0 : -offset_);
}

}
