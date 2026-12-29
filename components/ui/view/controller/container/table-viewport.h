/**
 * @file table-viewport.h
 * @brief Describe half-open row, frozen and scrollable column ranges.
 */

#ifndef XOS_UI_VIEW_CONTROLLER_CONTAINER_TABLE_VIEWPORT_H
#define XOS_UI_VIEW_CONTROLLER_CONTAINER_TABLE_VIEWPORT_H

#include "table-view.h"

namespace XOS::UI {

/**
 * @brief Describe half-open row, frozen and scrollable column ranges.
 */
struct TableView::Viewport {
    /**
     * @brief First row intersecting the viewport.
     */
    std::size_t first_row_ = 0;

    /**
     * @brief Exclusive upper bound of the visible row range.
     */
    std::size_t end_row_ = 0;

    /**
     * @brief Count of leading columns excluded from horizontal scrolling.
     */
    std::size_t frozen_ = 0;

    /**
     * @brief First scrollable column visible after the frozen region.
     */
    std::size_t first_column_ = 0;

    /**
     * @brief Exclusive upper bound of the visible column range.
     */
    std::size_t end_column_ = 0;

    /**
     * @brief Compare the stored values for equality.
     * @return True when both values compare equal.
     */
    bool operator==(const Viewport&) const = default;
};

}  // namespace XOS::UI

#endif  // XOS_UI_VIEW_CONTROLLER_CONTAINER_TABLE_VIEWPORT_H
