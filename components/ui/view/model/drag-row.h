/**
 * @file drag-row.h
 * @brief Track the source model, stable row identity and revision of a row drag.
 */

#ifndef XOS_UI_VIEW_MODEL_DRAG_ROW_H
#define XOS_UI_VIEW_MODEL_DRAG_ROW_H

#include "drag-drop.h"

namespace XOS::UI {

/**
 * @brief Track the source model, stable row identity and revision of a row drag.
 */
struct DragDrop::Row {
    /**
     * @brief Model supplying the current row identities and content.
     */
    std::shared_ptr<DataModel> model_;

    /**
     * @brief Stable identity used for lookup across updates.
     */
    RowId id_;

    /**
     * @brief Content version used to invalidate dependent state.
     */
    std::uint64_t revision_;
};

}  // namespace XOS::UI

#endif  // XOS_UI_VIEW_MODEL_DRAG_ROW_H
