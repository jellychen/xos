/**
 * @file element-stacking.cc
 * @brief Resolves sibling-local drawing and pointer order independently of Yoga.
 */

#include "element.h"

#include "element-children.h"

#include <algorithm>

namespace XOS::UI {

/**
 * @brief Update the parent's stacking snapshot and invalidate the affected pixels.
 * @param index Signed order relative to the element's direct siblings.
 */
void Element::SetZIndex(std::int32_t index) noexcept {
    if (z_index_ == index) {
        return;
    }
    const auto previous = z_index_;
    z_index_            = index;
    if (!parent_) {
        return;
    }
    if (previous == 0) {
        ++parent_->indexed_children_;
    } else if (index == 0) {
        --parent_->indexed_children_;
    }
    parent_->InvalidateChildStacking();
    if (decoration_) {
        // A shadow can contribute outside the transformed layout rectangle.
        parent_->Invalidate();
    } else {
        parent_->InvalidatePaint(GetTransformedBounds(parent_->GetChildOffset(*this)));
    }
}

/**
 * @brief Report the configured sibling-local stacking index.
 * @return Signed index, zero for the default order.
 */
std::int32_t Element::GetZIndex() const noexcept {
    return z_index_;
}

/**
 * @brief Resolve paint order without sorting or allocating for ordinary insertion-order containers.
 * @return Retained bottom-to-top sequence.
 */
std::shared_ptr<const Element::Children> Element::ReadStackedChildren() const {
    if (!children_) {
        return {};
    }
    if (!indexed_children_ || children_->order_.size() < 2) {
        return {children_, &children_->order_};
    }
    if (!stacked_children_) {
        auto sorted = std::make_shared<Children>(children_->order_);
        std::stable_sort(sorted->begin(), sorted->end(), [](const auto& left, const auto& right) {
            return left->z_index_ < right->z_index_;
        });
        stacked_children_ = std::move(sorted);
    }
    return stacked_children_;
}

/**
 * @brief Invalidate both the ordered siblings and the spatial index keyed by their positions.
 */
void Element::InvalidateChildStacking() noexcept {
    stacked_children_.reset();
    InvalidateChildSpatialIndex();
}

}
