/**
 * @file segment.h
 * @brief Places sketch primitives in space while preserving their analytical representation.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_SEGMENT_H
#define TS_SOLID_CURVE_SEGMENT_H

#include "circular-arc.h"
#include "curve.h"
#include "linear-image.h"
#include "spatial-arc.h"

#include "solid/surface/plane.h"

namespace XOS::TS::Solid {

/**
 * @brief Planar rational quadratic with unit endpoint weights and a positive middle weight.
 */
struct ConicSegment {
    /**
     * @brief Initial, interior and final control points.
     */
    glm::dvec2 start_, apex_, end_;

    /**
     * @brief Weight of the interior pole in projective coordinates.
     */
    double weight_;
};

/**
 * @brief A borrowed Bezier polygon of two through ten controls or a named sketch primitive.
 */
using SketchSegment =
    std::variant<PlanarLine, CircularArc, PlanarCubic, ConicSegment, std::span<const glm::dvec2>>;

/**
 * @brief Endpoint pair for a finite line in world coordinates.
 */
using SpatialLine = std::array<glm::dvec3, 2>;

/**
 * @brief Owned spatial segment, retaining native line and arc data before spline conversion.
 */
using PlacedSegment = std::variant<SpatialLine, SpatialArc, Curve>;

/**
 * @brief Places a directed sketch segment on a world frame.
 * @param segment Input geometry with any borrowed controls valid for the call.
 * @param plane Sketch origin and orthonormal axes.
 * @return Owned line, arc or homogeneous spline, or no value for invalid geometry.
 */
[[nodiscard]] std::optional<PlacedSegment> SegCurve(
    const SketchSegment& segment,
    const PlaneForm&     plane = {});

/**
 * @brief Converts a placed primitive into an exact unit-domain spline.
 * @param segment Owned segment. Move an existing spline to transfer its buffers.
 * @return Spatial spline, or no value for degenerate or unsupported arc geometry.
 */
[[nodiscard]] std::optional<Curve> SegmentSpline(PlacedSegment segment);

}

#endif
