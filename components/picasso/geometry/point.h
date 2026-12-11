/**
 * @file point.h
 * @brief A point in continuous path coordinates.
 */

#ifndef XOS_PICASSO_GEOMETRY_POINT_H
#define XOS_PICASSO_GEOMETRY_POINT_H

namespace XOS::Picasso {

/**
 * @brief A position relative to the image's upper-left origin.
 */
struct Point {
    /**
     * @brief Horizontal position in user units.
     */
    double x_ = 0.0;

    /**
     * @brief Vertical position in user units.
     */
    double y_ = 0.0;
};

}

#endif
