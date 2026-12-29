/**
 * @file grid-geometry.h
 * @brief Compare the input metrics used to calculate the last grid layout.
 */

#ifndef XOS_UI_VIEW_CONTROLLER_CONTAINER_GRID_GEOMETRY_H
#define XOS_UI_VIEW_CONTROLLER_CONTAINER_GRID_GEOMETRY_H

#include "include/core/SkSize.h"
#include <cstddef>

namespace XOS::UI::Detail {

/**
 * @brief Compare the input metrics used to calculate the last grid layout.
 */
struct GridGeometry {
    /**
     * @brief Available viewport dimensions in logical units.
     */
    SkSize bounds_;

    /**
     * @brief Backing scale along each axis for pixel alignment.
     */
    SkSize scale_;

    /**
     * @brief Number of entries represented by this range.
     */
    std::size_t count_;

    /**
     * @brief Number of columns sharing the available width.
     */
    std::size_t columns_;

    /**
     * @brief Minimum usable width of one cell.
     */
    float minimum_;

    /**
     * @brief Vertical extent used for layout and drawing.
     */
    float height_;

    /**
     * @brief Spacing between adjacent items in logical pixels.
     */
    float gap_;

    /**
     * @brief Space reserved along the grid boundary.
     */
    float inset_;

    /**
     * @brief True when horizontal positions must be mirrored for right-to-left layout.
     */
    bool rtl_;

    /**
     * @brief Whether the viewport reserves scrollbar space.
     */
    bool scrollbar_;

    /**
     * @brief Whether scrollbar space is retained across layout changes.
     */
    bool stable_;

    /**
     * @brief Compare the stored values for equality.
     * @return True when both values compare equal.
     */
    bool operator==(const GridGeometry&) const = default;
};

}  // namespace XOS::UI::Detail

#endif  // XOS_UI_VIEW_CONTROLLER_CONTAINER_GRID_GEOMETRY_H
