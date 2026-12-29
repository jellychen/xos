/**
 * @file recycled-row.h
 * @brief Retain reusable row map nodes without reallocating their indices.
 */

#ifndef XOS_UI_VIEW_CONTROLLER_CONTAINER_RECYCLED_ROW_H
#define XOS_UI_VIEW_CONTROLLER_CONTAINER_RECYCLED_ROW_H

#include "list-view.h"

namespace XOS::UI {

/**
 * @brief Retain reusable row map nodes without reallocating their indices.
 */
struct ListView::RecycledRow {
    /**
     * @brief Stable reference to the row being presented.
     */
    RealizedRows::node_type row_;

    /**
     * @brief Zero-based position in the parent collection.
     */
    RowIndices::node_type index_;
};

}  // namespace XOS::UI

#endif  // XOS_UI_VIEW_CONTROLLER_CONTAINER_RECYCLED_ROW_H
