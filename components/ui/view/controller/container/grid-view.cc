/**
 * @file grid-view.cc
 * @brief Declarative and native virtual-grid properties.
 */

#include "grid-view.h"

#include "list-grid.h"
#include "../../attr/attributes.h"

namespace XOS::UI {

/**
 * @brief Initialize the grid view.
 */
GridView::GridView() {
    grid_       = std::make_unique<Detail::GridLayout>();
    row_height_ = 96;
    SetClipToOutline(true);
}

/**
 * @brief Minimum automatic column width and uniform item height in logical units.
 * @param width Horizontal extent in the target coordinate space.
 * @param height Vertical extent in the target coordinate space.
 * @return True if the change to item size was accepted.
 */
bool GridView::SetItemSize(float width, float height) {
    if (!(width >= 1 && width <= 32767 && height >= 1 && height <= 32767)) {
        return false;
    }
    if (grid_->minimum_ == width && row_height_ == height) {
        return true;
    }
    grid_->minimum_ = width;
    row_height_     = height;
    ReconcileRows();
    Invalidate();
    return true;
}

/**
 * @brief Pass zero for adaptive columns. Fixed counts are limited to one item per device pixel.
 * @param columns Column definitions in display order.
 * @return True if the change to columns was accepted.
 */
bool GridView::SetColumns(std::size_t columns) {
    if (columns > Detail::GridLayout::max_columns_) {
        return false;
    }
    if (std::exchange(grid_->requested_columns_, columns) == columns) {
        return true;
    }
    ReconcileRows();
    Invalidate();
    return true;
}

/**
 * @brief Update the item gap.
 * @param gap Gap for item gap.
 * @return True if the change to item gap was accepted.
 */
bool GridView::SetItemGap(float gap) {
    if (!(gap >= 0 && gap <= 32767)) {
        return false;
    }
    if (std::exchange(grid_->gap_, gap) == gap) {
        return true;
    }
    ReconcileRows();
    Invalidate();
    return true;
}

/**
 * @brief Apply a declarative property or delegate an inherited attribute to the base view.
 * @param name Attribute name from the layout declaration.
 * @param value New property value.
 * @return True if the property was recognized and accepted.
 */
bool GridView::SetAttribute(std::string_view name, std::string_view value) {
    if (name == "columns") {
        if (value == "auto") {
            return SetColumns(0);
        }
        auto n = Detail::ParseNumber(value);
        return n && *n >= 1 && *n <= Detail::GridLayout::max_columns_ && *n == std::floor(*n) &&
               SetColumns(static_cast<std::size_t>(*n));
    }
    if (name == "item-width" || name == "item-height" || name == "item-gap" ||
        name == "item-radius") {
        auto n = Detail::ParseNumber(value);
        if (!n) {
            return false;
        }
        if (name == "item-width") {
            return SetItemSize(*n, row_height_);
        }
        if (name == "item-height") {
            return SetItemSize(grid_->minimum_, *n);
        }
        if (name == "item-gap") {
            return SetItemGap(*n);
        }
        if (!(*n >= 0 && *n <= 32767)) {
            return false;
        }
        if (std::exchange(grid_->radius_, *n) == *n) {
            return true;
        }
    } else if (name == "item-background" || name == "item-border-color" || name == "accent-color") {
        const auto color = Detail::ParseColor(value);
        if (!color) {
            return false;
        }
        auto& slot = name == "item-background"     ? grid_->background_
                     : name == "item-border-color" ? grid_->border_
                                                   : grid_->accent_;
        if (std::exchange(slot, *color) == *color) {
            return true;
        }
    } else {
        return ListView::SetAttribute(name, value);
    }
    if (binding_) {
        RefreshBoundRows();
    }
    return true;
}

/**
 * @brief Read the column count.
 * @return The current column count.
 */
std::size_t GridView::GetColumnCount() const noexcept {
    return grid_->columns_;
}

/**
 * @brief Half-open visible range, excluding the one-line reuse buffer on each side.
 * @return Current visible rows and columns.
 */
GridView::Viewport GridView::GetViewport() const noexcept {
    auto [first, end] = grid_->Range(offset_, GetBounds().height(), model_ ? model_->count_ : 0);
    return {first, end, GetColumnCount()};
}

/**
 * @brief Locate the item at the given position in the grid.
 * @param point Position to test in the target coordinate space.
 * @return The matching position, or no value if unavailable.
 */
std::optional<std::size_t> GridView::ItemAt(SkPoint point) const noexcept {
    if (!model_ || point.y() >= GetBounds().height()) {
        return {};
    }
    return grid_->Hit(point, offset_, model_->count_);
}

/**
 * @brief Visible part of an item in local logical coordinates, empty outside the viewport.
 * @param index Zero-based position in the collection.
 * @return The current item bounds.
 */
SkRect GridView::GetItemBounds(std::size_t index) const noexcept {
    if (!model_ || index >= model_->count_) {
        return {};
    }
    auto rect = grid_->Cell(index, offset_);
    if (!rect.intersect(SkRect::MakeWH(GetBounds().width(), GetBounds().height()))) {
        return {};
    }
    return rect;
}

/**
 * @brief Scroll the viewport until the requested item is in view.
 * @param id Stable row identity, independent of display order.
 * @return True if the operation succeeds.
 */
bool GridView::RevealItem(RowId id) {
    const auto data = GetDataModel();
    if (const auto index = data ? data->IndexOf(id) : std::nullopt) {
        RevealIndex(*index);
        return true;
    }
    return false;
}

}
