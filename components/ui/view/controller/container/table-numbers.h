/**
 * @file table-numbers.h
 * @brief Measure and draw short numeric cells with a shared typeface baseline.
 */

#ifndef XOS_UI_VIEW_CONTROLLER_CONTAINER_TABLE_NUMBERS_H
#define XOS_UI_VIEW_CONTROLLER_CONTAINER_TABLE_NUMBERS_H

#include "include/core/SkFont.h"
#include "include/core/SkCanvas.h"
#include <string_view>

namespace XOS::UI::Detail {

/**
 * @brief Measure and draw short numeric cells with a shared typeface baseline.
 */
struct TableNumbers {
    /**
     * @brief Font size corresponding to the cached number metrics.
     */
    float size_ = 0;

    /**
     * @brief Vertical offset of the numeric baseline.
     */
    float baseline_ = 0;

    /**
     * @brief Typeface and text metrics used for drawing.
     */
    SkFont font_;

    /**
     * @brief Whether initialization has completed successfully.
     */
    bool ready_ = false;

    /**
     * @brief Prepare reusable drawing data for table text.
     * @param size Requested dimensions.
     */
    void Prepare(float size);

    /**
     * @brief Render the prepared table decoration into the target canvas.
     * @param canvas Canvas borrowed for the drawing operation.
     * @param value New property value.
     * @param box Box.
     * @param ink Foreground color for drawing.
     * @param size Requested dimensions.
     * @param rtl Whether content flows from right to left.
     * @return True if the operation succeeds.
     */
    bool
    Draw(SkCanvas& canvas, std::string_view value, SkRect box, SkColor ink, float size, bool rtl);
};

}  // namespace XOS::UI::Detail

#endif  // XOS_UI_VIEW_CONTROLLER_CONTAINER_TABLE_NUMBERS_H
