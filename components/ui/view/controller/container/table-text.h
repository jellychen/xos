/**
 * @file table-text.h
 * @brief Retain shaped label content for a visible table row.
 */

#ifndef XOS_UI_VIEW_CONTROLLER_CONTAINER_TABLE_TEXT_H
#define XOS_UI_VIEW_CONTROLLER_CONTAINER_TABLE_TEXT_H

#include "../basic/label.h"
#include "../../model/selection-model.h"
#include <optional>

namespace XOS::UI::Detail {

/**
 * @brief Retain shaped label content for a visible table row.
 */
struct TableText final : Label {
    /**
     * @brief Initialize the table text with the supplied header.
     * @param header Header.
     */
    explicit TableText(bool header);

    /**
     * @brief Paint a single shaped label within the provided cell bounds.
     * @param canvas Canvas borrowed for the drawing operation.
     * @param box Box.
     * @param ink Foreground color for drawing.
     * @param size Requested dimensions.
     * @param rtl Whether content flows from right to left.
     */
    void PaintLine(SkCanvas& canvas, SkRect box, SkColor ink, float size, bool rtl);

    /**
     * @brief Stable identity used for lookup across updates.
     */
    std::optional<RowId> id_;

    /**
     * @brief True when horizontal positions must be mirrored for right-to-left layout.
     */
    bool rtl_ = false;
};

}  // namespace XOS::UI::Detail

#endif  // XOS_UI_VIEW_CONTROLLER_CONTAINER_TABLE_TEXT_H
