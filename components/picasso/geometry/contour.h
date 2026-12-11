/**
 * @file contour.h
 * @brief Internal polyline representation shared by filling and stroking.
 */

#ifndef XOS_PICASSO_GEOMETRY_CONTOUR_H
#define XOS_PICASSO_GEOMETRY_CONTOUR_H

#include "point.h"

#include <vector>

namespace XOS::Picasso::Detail {

/**
 * @brief Flattened subpath with its original explicit closure state.
 */
struct Contour {
    /**
     * @brief Polyline points in traversal order, excluding any implicit closing edge.
     */
    std::vector<Point> points_;

    /**
     * @brief Whether the final point connects to the first for stroking.
     */
    bool closed_ = false;
};

}

#endif
