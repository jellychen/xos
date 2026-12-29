/**
 * @file table-rounded.h
 * @brief Reuse rounded scrollbar and focus paths across stationary frames.
 */

#ifndef XOS_UI_VIEW_CONTROLLER_CONTAINER_TABLE_ROUNDED_H
#define XOS_UI_VIEW_CONTROLLER_CONTAINER_TABLE_ROUNDED_H

#include "include/core/SkPath.h"
#include "include/core/SkCanvas.h"

namespace XOS::UI::Detail {

/**
 * @brief Reuse rounded scrollbar and focus paths across stationary frames.
 */
struct TableRounded {
    /**
     * @brief Last rectangle used to construct the rounded path.
     */
    SkRect rect_ = SkRect::MakeEmpty();

    /**
     * @brief Path retained for subsequent lookup or drawing.
     */
    SkPath path_;

    /**
     * @brief Render the prepared table decoration into the target canvas.
     * @param canvas Canvas borrowed for the drawing operation.
     * @param rect Rectangle in local coordinates.
     * @param radius Corner radius in local units.
     * @param paint Paint parameters for drawing.
     */
    void Draw(SkCanvas& canvas, SkRect rect, float radius, const SkPaint& paint);
};

}  // namespace XOS::UI::Detail

#endif  // XOS_UI_VIEW_CONTROLLER_CONTAINER_TABLE_ROUNDED_H
