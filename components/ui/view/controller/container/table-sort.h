/**
 * @file table-sort.h
 * @brief Record a provider-managed sort request for a table column.
 */

#ifndef XOS_UI_VIEW_CONTROLLER_CONTAINER_TABLE_SORT_H
#define XOS_UI_VIEW_CONTROLLER_CONTAINER_TABLE_SORT_H

#include "table-view.h"

namespace XOS::UI {

/**
 * @brief Record a provider-managed sort request for a table column.
 */
struct TableView::Sort {
    /**
     * @brief Zero-based index of the column used for ordering.
     */
    std::size_t column_;

    /**
     * @brief True to request decreasing order.
     */
    bool descending_;

    /**
     * @brief Compare the stored values for equality.
     * @return True when both values compare equal.
     */
    bool operator==(const Sort&) const = default;
};

}  // namespace XOS::UI

#endif  // XOS_UI_VIEW_CONTROLLER_CONTAINER_TABLE_SORT_H
