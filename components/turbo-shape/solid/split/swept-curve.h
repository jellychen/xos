/**
 * @file swept-curve.h
 * @brief Describes a chain of spatial segments swept along a common direction.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SPLIT_SWEPT_CURVE_H
#define TS_SOLID_SPLIT_SWEPT_CURVE_H

#include "solid/curve/segment.h"

namespace XOS::TS::Solid {

/**
 * @brief Borrows an ordered wire in world coordinates for the duration of a split or query.
 */
struct SweptCurve {
    /**
     * @brief Lines, circular arcs and positive rational Bezier spans of degree one to nine.
     */
    std::span<const PlacedSegment> segments_;

    /**
     * @brief Sweep direction, oriented so the left side is along sweep cross tangent.
     */
    glm::dvec3 along_;
};

}

#endif
