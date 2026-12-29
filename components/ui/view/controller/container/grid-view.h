/**
 * @file grid-view.h
 * @brief A virtual, uniform tile collection backed by the shared list model and row pool.
 */

#ifndef XOS_UI_VIEW_CONTROLLER_CONTAINER_GRID_VIEW_H
#define XOS_UI_VIEW_CONTROLLER_CONTAINER_GRID_VIEW_H

#include "list-view.h"

namespace XOS::UI {

/**
 * @brief Virtualized list that arranges the visible model entries in columns.
 */
class GridView final : public ListView {
public:

    /**
     * @brief Range of rows and columns intersecting the visible area.
     */
    struct Viewport {
        /**
         * @brief Inclusive first visible item index.
         */
        std::size_t first_;

        /**
         * @brief Exclusive upper bound of the visible item range.
         */
        std::size_t end_;

        /**
         * @brief Number of items in a complete row.
         */
        std::size_t columns_;
    };

    /**
     * @brief Initialize the grid view.
     */
    GridView();

    /**
     * @brief Apply a declarative property or delegate an inherited attribute to the base view.
     * @param name Attribute name from the layout declaration.
     * @param value New property value.
     * @return True if the property was recognized and accepted.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Minimum automatic column width and uniform item height in logical units.
     * @param width Horizontal extent in the target coordinate space.
     * @param height Vertical extent in the target coordinate space.
     * @return True if the change to item size was accepted.
     */
    bool SetItemSize(float width, float height);

    /**
     * @brief Update the item gap.
     * @param gap Gap for item gap.
     * @return True if the change to item gap was accepted.
     */
    bool SetItemGap(float gap);

    /**
     * @brief Pass zero for adaptive columns. Fixed counts are limited to one item per device pixel.
     * @param columns Column definitions in display order.
     * @return True if the change to columns was accepted.
     */
    bool SetColumns(std::size_t columns);

    /**
     * @brief Read the column count.
     * @return The current column count.
     */
    [[nodiscard]] std::size_t GetColumnCount() const noexcept;

    /**
     * @brief Half-open visible range, excluding the one-line reuse buffer on each side.
     * @return Current visible rows and columns.
     */
    [[nodiscard]] Viewport GetViewport() const noexcept;

    /**
     * @brief Locate the item at the given position in the grid.
     * @param point Position to test in the target coordinate space.
     * @return The matching position, or no value if unavailable.
     */
    [[nodiscard]] std::optional<std::size_t> ItemAt(SkPoint point) const noexcept;

    /**
     * @brief Visible part of an item in local logical coordinates, empty outside the viewport.
     * @param index Zero-based position in the collection.
     * @return The current item bounds.
     */
    [[nodiscard]] SkRect GetItemBounds(std::size_t index) const noexcept;

    /**
     * @brief Scroll the viewport until the requested item is in view.
     * @param id Stable row identity, independent of display order.
     * @return True if the operation succeeds.
     */
    bool RevealItem(RowId id);
};

}

#endif  // XOS_UI_VIEW_CONTROLLER_CONTAINER_GRID_VIEW_H
