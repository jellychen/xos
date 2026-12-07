/**
 * @file scroll-view.cc
 * @brief Implements Yoga overflow measurement and scroll coordinate translation.
 */

#include "scroll-view.h"

#include "../../attr/attributes.h"
#include "../controller/scroll-bar.h"

#include <algorithm>
#include <cmath>

namespace XOS::UI {

/**
 * @brief Allow children to measure beyond the viewport on the vertical axis.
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
    if (name == "smooth-scrolling") {
        if (const auto enabled = Detail::ParseBoolean(value)) {
            SetSmoothScrolling(*enabled);
            return true;
        }
        return false;
    }
    if (name == "scrollbar") {
        if (auto visible = Detail::ParseBoolean(value)) {
            show_scrollbar_ = *visible;
            scrollbar_->SetVisible(show_scrollbar_ && maximum_ > 0);
            return true;
        }
        return false;
    }
    if (name.starts_with("scrollbar-")) {
        return scrollbar_->SetAttribute(name.substr(10), value);
    }
    if (name == "scroll-y") {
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
        Invalidate();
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
    maximum_          = std::max(0.f, bottom - GetBounds().height());
    offset_           = std::min(requested_, maximum_);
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
    const auto target = std::clamp(offset_ + event.scroll_y_, 0.f, maximum_);
    if (!std::isfinite(event.scroll_y_) || target == offset_) {
        return false;
    }
    if (scroll_motion_.IsEnabled() && event.scroll_source_ == PointerEvent::ScrollSource::WHEEL &&
        HasDisplayClock()) {
        if (scroll_motion_.Queue(offset_, event.scroll_y_, maximum_, Window::Clock::now())) {
            Invalidate();
            return true;
        }
        return false;
    }
    if (!scroll_motion_.IsEnabled() && event.scroll_source_ == PointerEvent::ScrollSource::MOMENTUM) {
        return true;
    }
    ScrollTo(target);
    return true;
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
    return scroll_motion_.IsActive();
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
