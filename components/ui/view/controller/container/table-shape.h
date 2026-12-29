/**
 * @file table-shape.h
 * @brief Cache a transformed tree glyph until its source or placement changes.
 */

#ifndef XOS_UI_VIEW_CONTROLLER_CONTAINER_TABLE_SHAPE_H
#define XOS_UI_VIEW_CONTROLLER_CONTAINER_TABLE_SHAPE_H

#include "include/core/SkMatrix.h"
#include "include/core/SkPath.h"

namespace XOS::UI::Detail {

/**
 * @brief Cache a transformed tree glyph until its source or placement changes.
 */
struct TableShape {
    /**
     * @brief Origin of the data retained for the current operation.
     */
    const SkPath* source_ = nullptr;

    /**
     * @brief Matrix mapping the reusable outline into local coordinates.
     */
    SkMatrix transform_ = SkMatrix::I();

    /**
     * @brief Path retained for subsequent lookup or drawing.
     */
    SkPath path_;
};

}  // namespace XOS::UI::Detail

#endif  // XOS_UI_VIEW_CONTROLLER_CONTAINER_TABLE_SHAPE_H
