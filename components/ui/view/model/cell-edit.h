/**
 * @file cell-edit.h
 * @brief Identify a replacement string for one stable row and column.
 */

#ifndef XOS_UI_VIEW_MODEL_CELL_EDIT_H
#define XOS_UI_VIEW_MODEL_CELL_EDIT_H

#include "data-model.h"

namespace XOS::UI {

/**
 * @brief Identify a replacement string for one stable row and column.
 */
struct DataModel::CellEdit {
    /**
     * @brief Stable row identity preserved when the display order changes.
     */
    RowId id_;

    /**
     * @brief Zero-based index in the table column definition.
     */
    std::size_t column_;

    /**
     * @brief Replacement cell text owned by the pending edit.
     */
    std::string value_;
};

}  // namespace XOS::UI

#endif  // XOS_UI_VIEW_MODEL_CELL_EDIT_H
