/**
 * @file table-cell.h
 * @brief Identify a table cell by stable row ID and column position.
 */

#ifndef XOS_UI_VIEW_CONTROLLER_CONTAINER_TABLE_CELL_H
#define XOS_UI_VIEW_CONTROLLER_CONTAINER_TABLE_CELL_H

#include "table-view.h"

namespace XOS::UI {

/**
 * @brief Identify a table cell by stable row ID and column position.
 */
struct TableView::Cell {
    /**
     * @brief Stable row identity preserved when the display order changes.
     */
    RowId id_;

    /**
     * @brief Zero-based index in the table column definition.
     */
    std::size_t column_;

    /**
     * @brief Compare the stored values for equality.
     * @return True when both values compare equal.
     */
    bool operator==(const Cell&) const = default;
};

}  // namespace XOS::UI

#endif  // XOS_UI_VIEW_CONTROLLER_CONTAINER_TABLE_CELL_H
