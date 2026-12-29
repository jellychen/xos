/**
 * @file table-colors.h
 * @brief Supply colors for table cells, dividers, headers and interaction states.
 */

#ifndef XOS_UI_VIEW_CONTROLLER_CONTAINER_TABLE_COLORS_H
#define XOS_UI_VIEW_CONTROLLER_CONTAINER_TABLE_COLORS_H

#include "include/core/SkColor.h"

namespace XOS::UI::Detail {

/**
 * @brief Supply colors for table cells, dividers, headers and interaction states.
 */
struct TableColors {
    /**
     * @brief Foreground color used for text and vector marks.
     */
    SkColor ink_ = 0xff21242b;

    /**
     * @brief Fill behind column headings.
     */
    SkColor header_ = 0xfff5f6f8;

    /**
     * @brief Foreground color for less prominent text.
     */
    SkColor secondary_ = 0xff555b68;

    /**
     * @brief Cell divider color.
     */
    SkColor line_ = 0xffdedfe6;

    /**
     * @brief Fill behind the row under the pointer.
     */
    SkColor hover_ = 0xfff1f3f6;

    /**
     * @brief Fill used to indicate the active selection.
     */
    SkColor highlight_ = 0xffdceaff;

    /**
     * @brief Accent color for active and selected controls.
     */
    SkColor accent_ = 0xff2468ef;

    /**
     * @brief Scrollbar thumb color.
     */
    SkColor thumb_ = 0x88657082;
};

}  // namespace XOS::UI::Detail

#endif  // XOS_UI_VIEW_CONTROLLER_CONTAINER_TABLE_COLORS_H
