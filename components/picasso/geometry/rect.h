/**
 * @file rect.h
 * @brief Continuous rectangle used by the public drawing API.
 */

#ifndef XOS_PICASSO_GEOMETRY_RECT_H
#define XOS_PICASSO_GEOMETRY_RECT_H

namespace XOS::Picasso {

/**
 * @brief A rectangle in user or device units, with signed extents.
 */
struct Rect {
    /**
     * @brief Horizontal origin in user units.
     */
    double x_ = 0.0;

    /**
     * @brief Vertical origin in user units.
     */
    double y_ = 0.0;

    /**
     * @brief Signed horizontal extent in user units.
     */
    double width_ = 0.0;

    /**
     * @brief Signed vertical extent in user units.
     */
    double height_ = 0.0;
};

}

#endif
