/**
 * @file split-view.cc
 * @brief Implements mouse and keyboard resizing of Yoga panes.
 */

#include "split-view.h"

#include "view/attr/attributes.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief Declarative property names.
 */
constexpr char kOrientationAttribute[]        = "orientation";
constexpr char kDividerSizeAttribute[]        = "divider-size";
constexpr char kDividerColorAttribute[]       = "divider-color";
constexpr char kActiveDividerColorAttribute[] = "active-divider-color";

/**
 * @brief Text, formats and tokens used by this implementation.
 */
constexpr char kHorizontal[] = "horizontal";
constexpr char kVertical[]   = "vertical";

/**
 * @brief Event names used to route actions through the view tree.
 */
constexpr char kDividerMovedEvent[] = "divider-moved";

}

/**
 * @brief Allocate a row as the default split axis.
 */
SplitView::SplitView() {
    SetOrientation(Orientation::HORIZONTAL);
    static_cast<void>(SetDividerSize(divider_size_));
}

/**
 * @brief Dispatch declarative divider geometry, colors and split orientation.
 * @param name Declarative property name.
 * @param value UTF-8 property value.
 * @return True if the property was applied.
 */
bool SplitView::SetAttribute(std::string_view name, std::string_view value) {
    if (name == kOrientationAttribute) {
        if (value != kHorizontal && value != kVertical) {
            return false;
        }
        SetOrientation(value == kHorizontal ? Orientation::HORIZONTAL : Orientation::VERTICAL);
        return true;
    }
    if (name == kDividerSizeAttribute) {
        const auto size = Detail::ParseNumber(value);
        return size && SetDividerSize(*size);
    }
    if (name == kDividerColorAttribute || name == kActiveDividerColorAttribute) {
        const auto color = Detail::ParseColor(value);
        if (!color) {
            return false;
        }
        (name == kDividerColorAttribute ? divider_color_ : active_color_) = *color;
        Invalidate();
        return true;
    }
    return ElementGroup::SetAttribute(name, value);
}

/**
 * @brief Apply the selected axis through Yoga's row or column flex direction.
 * @param orientation Requested layout axis.
 */
void SplitView::SetOrientation(Orientation orientation) {
    orientation_ = orientation;
    dragging_    = false;
    const auto direction =
        orientation == Orientation::HORIZONTAL ? YGFlexDirectionRow : YGFlexDirectionColumn;
    EditLayout([direction](YGNodeRef node) { YGNodeStyleSetFlexDirection(node, direction); });
}

/**
 * @brief Use the Yoga gap as both divider location and hit target.
 * @param size Logical divider thickness.
 * @return True when size is within the supported range.
 */
bool SplitView::SetDividerSize(float size) {
    if (!std::isfinite(size) || size < 1 || size > 64) {
        return false;
    }
    divider_size_ = size;
    dragging_     = false;
    EditLayout([size](YGNodeRef node) { YGNodeStyleSetGap(node, YGGutterAll, size); });
    return true;
}

/**
 * @brief Inspect the gap currently separating two visible pane bounds.
 * @param index Index of the divider's preceding pane.
 * @return Local rectangle, empty when there is no usable gap.
 */
SkRect SplitView::GetDividerBounds(std::size_t index) const noexcept {
    const auto divider = FindDivider(index);
    return divider ? divider->bounds_ : SkRect::MakeEmpty();
}

/**
 * @brief Validate and attach a pane before recomputing divider identities.
 * @param index Requested pane position.
 * @param child Detached SplitPane.
 * @return True on a valid attachment.
 */
bool SplitView::InsertChild(std::size_t index, std::shared_ptr<Element> child) {
    if (!dynamic_cast<SplitPane*>(child.get()) ||
        !ElementGroup::InsertChild(index, std::move(child))) {
        return false;
    }
    selected_.reset();
    dragging_ = false;
    return true;
}

/**
 * @brief Reorder panes and cancel divider selection tied to the former order.
 * @param from Current index.
 * @param to Final index.
 * @return True for valid indices.
 */
bool SplitView::MoveChild(std::size_t from, std::size_t to) {
    if (!ElementGroup::MoveChild(from, to)) {
        return false;
    }
    if (from != to) {
        selected_.reset();
        dragging_ = false;
    }
    return true;
}

/**
 * @brief Detach a pane and cancel references to its old divider position.
 * @param child Direct child to detach.
 * @return Detached pane, or null if absent.
 */
std::shared_ptr<Element> SplitView::RemoveChild(const Element& child) {
    auto pane = ElementGroup::RemoveChild(child);
    if (pane) {
        selected_.reset();
        dragging_ = false;
    }
    return pane;
}

/**
 * @brief Derive the divider from the actual gap, which also handles right-to-left placement.
 * @param index Pane preceding the divider in tree order.
 * @return Visible adjacent panes with a positive gap.
 */
std::optional<SplitView::Divider> SplitView::FindDivider(std::size_t index) const noexcept {
    const auto panes = GetChildren();
    if (index >= panes.size() || !panes[index]->IsVisible()) {
        return {};
    }
    const auto next = std::find_if(
        panes.begin() + index + 1, panes.end(), [](const auto& pane) { return pane->IsVisible(); });
    if (next == panes.end()) {
        return {};
    }
    auto&      first  = static_cast<SplitPane&>(*panes[index]);
    auto&      second = static_cast<SplitPane&>(**next);
    const auto a      = first.GetBounds();
    const auto b      = second.GetBounds();
    if (orientation_ == Orientation::VERTICAL) {
        const auto gap = SkRect::MakeLTRB(
            std::min(a.left(), b.left()), a.bottom(), std::max(a.right(), b.right()), b.top());
        return gap.isEmpty() ? std::nullopt : std::optional(Divider{first, second, gap, 1});
    }
    const bool rtl = a.left() > b.left();
    const auto gap = SkRect::MakeLTRB(
        rtl ? b.right() : a.right(),
        std::min(a.top(), b.top()),
        rtl ? a.left() : b.left(),
        std::max(a.bottom(), b.bottom()));
    return gap.isEmpty() ? std::nullopt
                         : std::optional(Divider{first, second, gap, rtl ? -1.f : 1.f});
}

/**
 * @brief Find a usable divider in one circular scan of the pane list.
 * @param start First pane index to test.
 * @return Divider index, or none if fewer than two panes have a gap.
 */
std::optional<std::size_t> SplitView::FindNextDivider(std::size_t start) const noexcept {
    const auto count = GetChildren().size();
    for (std::size_t offset = 0; offset < count; ++offset) {
        const auto index = (start + offset) % count;
        if (FindDivider(index)) {
            return index;
        }
    }
    return {};
}

/**
 * @brief Redistribute only the space above the preferred minimums of an adjacent pair.
 * @param index Divider index reported with the event.
 * @param divider Current pair and geometry.
 * @param requested Requested first pane size in logical pixels.
 */
void SplitView::ResizeDivider(std::size_t index, const Divider& divider, float requested) {
    const bool horizontal = orientation_ == Orientation::HORIZONTAL;
    const auto a          = divider.first_.GetBounds();
    const auto b          = divider.second_.GetBounds();
    const auto minimum    = divider.first_.GetMinimumSize();
    const auto pairSize   = horizontal ? a.width() + b.width() : a.height() + b.height();
    const auto extra      = pairSize - minimum - divider.second_.GetMinimumSize();
    const auto oldWeight  = divider.first_.GetWeight();
    const auto weight     = oldWeight + divider.second_.GetWeight();
    if (extra <= 0 || weight <= 0) {
        return;
    }
    const auto fraction = std::clamp((requested - minimum) / extra, 0.f, 1.f);
    const auto limit    = SplitPane::max_weight_;
    const auto next =
        std::clamp(weight * fraction, std::max(0.f, weight - limit), std::min(weight, limit));
    if (next == oldWeight) {
        return;
    }
    static_cast<void>(divider.first_.SetWeight(next));
    static_cast<void>(divider.second_.SetWeight(weight - next));
    static_cast<void>(EmitEvent(kDividerMovedEvent, std::to_string(index)));
}

/**
 * @brief Draw one divider for every adjacent visible pair of panes.
 * @param canvas Borrowed clipped Skia canvas.
 * @param bounds Unused local container bounds.
 */
void SplitView::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    static_cast<void>(bounds);
    const bool showFocus =
        GetStates().Has(ElementState::FOCUS) && !HasPointerFocus() && HasActiveWindow();
    SkPaint paint;
    auto    active = selected_;
    if (showFocus && (!active || !FindDivider(*active))) {
        active = FindNextDivider(0);
    }
    for (std::size_t index = 0; index < GetChildren().size(); ++index) {
        if (const auto divider = FindDivider(index)) {
            paint.setColor(
                index == active && (showFocus || dragging_) ? active_color_ : divider_color_);
            canvas.drawRect(divider->bounds_, paint);
        }
    }
}

/**
 * @brief Enable region-aware cursor selection for this control.
 * @return Default cursor for this control.
 */
CursorKind SplitView::GetDefaultCursorKind() const noexcept {
    return CursorKind::ARROW;
}

/**
 * @brief Match the cursor to the active area or retained gesture.
 * @param position Pointer in local logical pixels.
 * @param captured True while this control owns the gesture.
 * @return Preferred native cursor, or AUTO outside the interactive area.
 */
CursorKind SplitView::GetDefaultCursorKindAt(SkPoint position, bool captured) const noexcept {
    const auto cursor = orientation_ == Orientation::HORIZONTAL ? CursorKind::COL_RESIZE
                                                                : CursorKind::ROW_RESIZE;
    if (captured) {
        return dragging_ ? cursor : CursorKind::AUTO;
    }
    for (std::size_t index = 0; index < GetChildren().size(); ++index) {
        if (GetDividerBounds(index).contains(position.x(), position.y())) {
            return cursor;
        }
    }
    return CursorKind::AUTO;
}

/**
 * @brief Convert the gesture's position to an adjacent pane size.
 * @param event Pointer event in SplitView coordinates.
 * @return True for a consumed press, drag or release.
 */
bool SplitView::OnPointer(const PointerEvent& event) {
    const bool horizontal = orientation_ == Orientation::HORIZONTAL;
    const auto position   = horizontal ? event.x_ : event.y_;
    if (event.type_ == PointerEvent::Type::DOWN) {
        for (std::size_t index = 0; index < GetChildren().size(); ++index) {
            if (const auto divider = FindDivider(index);
                divider && divider->bounds_.contains(event.x_, event.y_)) {
                selected_      = index;
                dragging_      = true;
                last_position_ = position;
                drag_neighbor_ = divider->second_.weak_from_this();
                grab_offset_   = position - (horizontal ? divider->bounds_.centerX()
                                                        : divider->bounds_.centerY());
                Invalidate();
                return true;
            }
        }
        dragging_ = false;
        return false;
    }
    if (!dragging_ || !selected_ || event.type_ == PointerEvent::Type::SCROLL) {
        return false;
    }
    if (event.type_ == PointerEvent::Type::CANCEL || event.type_ == PointerEvent::Type::UP) {
        dragging_ = false;
        Invalidate();
    }
    if (event.type_ != PointerEvent::Type::CANCEL && std::isfinite(position) &&
        position != last_position_) {
        last_position_ = position;
        if (const auto divider = FindDivider(*selected_);
            divider && drag_neighbor_.lock().get() == &divider->second_) {
            const auto center =
                horizontal ? divider->bounds_.centerX() : divider->bounds_.centerY();
            const auto first = divider->first_.GetBounds();
            const auto size  = horizontal ? first.width() : first.height();
            const auto delta = (position - grab_offset_ - center) * divider->direction_;
            if (delta != 0) {
                ResizeDivider(*selected_, *divider, size + delta);
            }
        } else {
            dragging_ = false;
            Invalidate();
        }
    }
    return true;
}

/**
 * @brief Participate in tab traversal when at least one divider is usable.
 * @return True when a visible divider can be selected.
 */
bool SplitView::AcceptsFocus() const noexcept {
    return FindNextDivider(0).has_value();
}

/**
 * @brief Update the divider focus ring and end any interrupted drag.
 * @param focused Current focus state.
 */
void SplitView::OnFocusChanged(bool focused) {
    if (!focused) {
        dragging_ = false;
    }
    Invalidate();
}

/**
 * @brief Apply keyboard resizing against live weights even between layout passes.
 * @param event Portable key command.
 * @return True when the command was consumed by the splitter.
 */
bool SplitView::OnTextInput(const TextInputEvent& event) {
    if (event.type_ != TextInputEvent::Type::COMMAND) {
        return false;
    }
    if (event.command_ == TextCommand::ACTIVATE || event.command_ == TextCommand::ENTER) {
        selected_ = FindNextDivider(selected_ ? *selected_ + 1 : 0);
        Invalidate();
        return selected_.has_value();
    }
    if (!selected_ || !FindDivider(*selected_)) {
        selected_ = FindNextDivider(0);
    }
    if (!selected_) {
        return false;
    }
    const auto divider    = *FindDivider(*selected_);
    const bool horizontal = orientation_ == Orientation::HORIZONTAL;
    const auto decrease   = horizontal ? TextCommand::LEFT : TextCommand::UP;
    const auto increase   = horizontal ? TextCommand::RIGHT : TextCommand::DOWN;
    if (event.command_ == TextCommand::HOME || event.command_ == TextCommand::END) {
        ResizeDivider(
            *selected_,
            divider,
            event.command_ == TextCommand::HOME ? 0.f : std::numeric_limits<float>::max());
        return true;
    }
    if (event.command_ != decrease && event.command_ != increase) {
        return false;
    }
    const auto a       = divider.first_.GetBounds();
    const auto b       = divider.second_.GetBounds();
    const auto minimum = divider.first_.GetMinimumSize();
    const auto extra   = (horizontal ? a.width() + b.width() : a.height() + b.height()) - minimum -
                       divider.second_.GetMinimumSize();
    const auto weight = divider.first_.GetWeight() + divider.second_.GetWeight();
    if (weight > 0 && extra > 0) {
        const auto effective = minimum + extra * divider.first_.GetWeight() / weight;
        const auto direction =
            event.command_ == increase ? divider.direction_ : -divider.direction_;
        ResizeDivider(*selected_, divider, effective + direction * (event.extend_ ? 1.f : 8.f));
    }
    return true;
}

}
