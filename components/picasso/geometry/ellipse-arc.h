/**
 * @file ellipse-arc.h
 * @brief Elliptical arcs used by endpoint-based document formats.
 */

#ifndef XOS_PICASSO_GEOMETRY_ELLIPSE_ARC_H
#define XOS_PICASSO_GEOMETRY_ELLIPSE_ARC_H

#include "path.h"

namespace XOS::Picasso::Detail {

/**
 * @brief Appends an elliptical arc as cubic Bézier segments.
 * @param path Path already positioned at the arc start.
 * @param start Arc start in user units.
 * @param end Arc endpoint in user units.
 * @param radius Nonnegative ellipse radii in user units.
 * @param rotation Rotation from the positive x axis in radians.
 * @param largeArc Whether to use the greater of the available sweep magnitudes.
 * @param clockwise Whether the arc travels in the positive angular direction.
 */
void AppendEllipseArc(
    Path&  path,
    Point  start,
    Point  end,
    Point  radius,
    double rotation,
    bool   largeArc,
    bool   clockwise);

}

#endif
