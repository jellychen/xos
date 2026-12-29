/**
 * @file list-view-accessibility.cc
 * @brief Exposes logical virtual rows without retaining their reusable visual components.
 */

#include "list-view.h"
#include "list-grid.h"

#include "../basic/scroll-bar.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace XOS::UI {

/**
 * @brief Publish callbacks for model-backed names and default actions.
 * @param describe Optional read-only display name callback.
 * @param activate Optional action callback taking a logical row index.
 * @param enabled Accessible rows to apply.
 */
void ListView::SetAccessibleRows(DescribeRow describe, ActivateRow activate, IsRowEnabled enabled) {
    auto nameCallback = describe ? std::make_shared<DescribeRow>(std::move(describe)) : nullptr;
    auto activation =
        nameCallback && activate ? std::make_shared<ActivateRow>(std::move(activate)) : nullptr;
    accessible_row_enabled_ =
        nameCallback && enabled ? std::make_shared<IsRowEnabled>(std::move(enabled)) : nullptr;
    describe_accessible_row_ = std::move(nameCallback);
    activate_accessible_row_ = std::move(activation);
    ++accessibility_generation_;
    InvalidateAccessibilityTree();
}

/**
 * @brief Expose a list only when the application supplies row semantics.
 * @return LIST when configured, otherwise NONE.
 */
AccessibilityRole ListView::GetAccessibilityRole() const noexcept {
    return describe_accessible_row_ ? AccessibilityRole::LIST : AccessibilityRole::NONE;
}

/**
 * @brief Derive visible row indices using the same cumulative geometry as rendering.
 * @param node Mutable semantic list attributes.
 */
void ListView::DescribeAccessibility(AccessibilityNode& node) const {
    AccessibilityList list{.generation_ = accessibility_generation_};
    const auto        viewport = static_cast<double>(GetBounds().height());
    if (model_ && model_ == realized_model_) {
        list.count_ = model_->count_;
        if (list.count_ != 0 && viewport > 0) {
            const auto& heights = model_->heights_;
            const auto  rowsEnd = GetRowTop(*model_, list.count_);
            const auto  top     = std::min(rowsEnd, offset_);
            const auto  bottom  = std::min(rowsEnd, offset_ + viewport);
            if (grid_) {
                const auto range    = grid_->Range(offset_, viewport, list.count_);
                list.visible_begin_ = range.first;
                list.visible_end_   = range.second;
            } else if (heights.IsEmpty()) {
                list.visible_begin_ = static_cast<std::size_t>(std::floor(top / row_height_));
                list.visible_end_   = std::min(
                    list.count_, static_cast<std::size_t>(std::ceil(bottom / row_height_)));
            } else {
                list.visible_begin_ = heights.Find(top, false);
                list.visible_end_   = heights.Find(bottom, true);
            }
        }
    }
    node.list_ = list;
}

/**
 * @brief Verify a native row against the currently reconciled model.
 * @param row Logical index and model generation.
 * @return True if the row may still be read or acted upon.
 */
bool ListView::HasAccessibilityRow(AccessibilityRowId row) const noexcept {
    return describe_accessible_row_ && model_ && model_ == realized_model_ &&
           row.generation_ == accessibility_generation_ && row.index_ < model_->count_;
}

/**
 * @brief Identify a row by its logical offset without reading labels or touching visual rows.
 * @param point Position relative to the list viewport.
 * @return Live logical row, or no value outside its content area.
 */
std::optional<AccessibilityRowId> ListView::HitTestAccessibilityRow(SkPoint point) const noexcept {
    if (!describe_accessible_row_ || !model_ || model_ != realized_model_ ||
        !SkRect::MakeWH(GetAccessibilityRowWidth(), GetBounds().height())
             .contains(point.x(), point.y())) {
        return {};
    }
    if (grid_) {
        const auto index = grid_->Hit(point, offset_, model_->count_);
        if (!index) {
            return {};
        }
        return AccessibilityRowId{accessibility_generation_, *index};
    }
    const auto offset = offset_ + point.y();
    if (offset >= GetRowTop(*model_, model_->count_)) {
        return {};
    }
    const auto& heights = model_->heights_;
    const auto  index   = heights.IsEmpty()
                              ? static_cast<std::size_t>(std::floor(offset / row_height_))
                              : heights.Find(offset, false);
    return AccessibilityRowId{accessibility_generation_, index};
}

/**
 * @brief Read the row width used by geometry queries and the row hit test.
 * @return Current list width minus the reserved scrollbar region.
 */
float ListView::GetAccessibilityRowWidth() const noexcept {
    if (grid_) {
        return static_cast<float>(grid_->width_);
    }
    return reserved_scrollbar_ ? scrollbar_->GetBounds().left() : GetBounds().width();
}

/**
 * @brief Describe a logical row without binding an offscreen element.
 * @param row Logical index and model generation.
 * @return Semantic row in list coordinates, or empty when the model expires.
 */
std::optional<AccessibilityNode> ListView::DescribeAccessibilityRow(AccessibilityRowId row) const {
    if (!HasAccessibilityRow(row)) {
        return {};
    }
    const auto describe   = describe_accessible_row_;
    auto       name       = (*describe)(row.index_);
    const auto rowEnabled = accessible_row_enabled_;
    const bool enabled =
        IsEnabled() && HasAccessibilityRow(row) && (!rowEnabled || (*rowEnabled)(row.index_));
    if (!HasAccessibilityRow(row)) {
        return {};
    }
    const auto        top    = GetRowTop(*model_, row.index_) - offset_;
    const auto        bottom = GetRowTop(*model_, row.index_ + 1) - offset_;
    const auto        width  = GetAccessibilityRowWidth();
    AccessibilityNode node{
        .role_ = AccessibilityRole::ROW,
        .bounds_ =
            grid_ ? grid_->Cell(row.index_, offset_)
                  : SkRect::MakeLTRB(0, static_cast<float>(top), width, static_cast<float>(bottom)),
        .name_          = std::move(name),
        .enabled_       = enabled,
        .row_pressable_ = enabled && static_cast<bool>(activate_accessible_row_)};
    if (const auto data = GetDataModel()) {
        if (auto id = data->IdAt(row.index_)) {
            node.value_ = data->Selection().Contains(*id);
        }
    }
    return node;
}

/**
 * @brief Scroll or activate an item through the logical row model.
 * @param row Logical index and model generation.
 * @param action Assistive client operation.
 * @return True when handled without targeting a recycled row.
 */
bool ListView::PerformAccessibilityRowAction(AccessibilityRowId row, AccessibilityAction action) {
    if (!IsEnabled() || !HasAccessibilityRow(row)) {
        return false;
    }
    if (action == AccessibilityAction::PRESS) {
        if (const auto enabled = accessible_row_enabled_;
            enabled && (!(*enabled)(row.index_) || !HasAccessibilityRow(row))) {
            return false;
        }
        if (const auto activate = activate_accessible_row_) {
            (*activate)(row.index_);
            return true;
        }
        return false;
    }
    if (action != AccessibilityAction::SCROLL_TO_VISIBLE) {
        return false;
    }

    RevealIndex(row.index_);
    return HasAccessibilityRow(row);
}

}
