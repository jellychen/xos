/**
 * @file surface-line.h
 * @brief Reports signed points and coincident intervals on a bounded tensor surface.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_SURFACE_LINE_H
#define TS_SOLID_QUERY_SURFACE_LINE_H

#include "line-hit.h"
#include "surface-line-query.h"

#include "solid/surface/surface.h"

#include <utility>

namespace XOS::TS::Solid {

/**
 * @brief A resolved line query with isolated solutions separate from coincident intervals.
 */
struct LineIntersections {
    /**
     * @brief Isolated meetings in increasing signed distance.
     */
    std::vector<LineHit> points_;

    /**
     * @brief Start and end of each coincident run in increasing signed distance.
     */
    std::vector<std::pair<LineHit, LineHit>> intervals_;
};

/**
 * @brief Intersects a tensor over a UV rectangle, optionally bounding the line or firing a ray.
 * @param surface Bounded positive-weight support.
 * @param query Domain and line constraints, applied during the solve.
 * @return Ordered hits, empty on a miss or absent on an invalid query.
 */
[[nodiscard]] std::optional<LineIntersections> IntersectSurfaceLine(
    const Surface&          surface,
    const SurfaceLineQuery& query);

/**
 * @brief Reuses storage across constrained line queries.
 * @param surface Bounded positive-weight support.
 * @param query Domain and line constraints, applied during the solve.
 * @param result Cleared before validating the request.
 * @return True for a resolved query, including a miss.
 */
[[nodiscard]] bool IntersectSurfaceLine(
    const Surface&          surface,
    const SurfaceLineQuery& query,
    LineIntersections&      result);

/**
 * @brief Intersects a positive-weight tensor surface over its full natural domain.
 * @param surface Bounded NURBS support.
 * @param through Finite line origin in world coordinates.
 * @param direction Finite nonzero vector. Its magnitude does not change the distances.
 * @param tolerance Positive model tolerance for near tangencies and coincident intervals.
 * @return Ordered points and intervals, empty on a miss, absent on ambiguity or invalid input.
 */
[[nodiscard]] std::optional<LineIntersections> IntersectSurfaceLine(
    const Surface& surface,
    glm::dvec3     through,
    glm::dvec3     direction,
    double         tolerance = 1.e-5);

/**
 * @brief Reuses both result buffers across repeated intersections with tensor surfaces.
 * @param surface Bounded NURBS support.
 * @param through Finite line origin in world coordinates.
 * @param direction Nonzero finite vector.
 * @param result Replaced on success and cleared on failure. Capacity is retained.
 * @param tolerance Positive model tolerance for near tangencies and coincident intervals.
 * @return True for a resolved query, including a miss.
 */
[[nodiscard]] bool IntersectSurfaceLine(
    const Surface&     surface,
    glm::dvec3         through,
    glm::dvec3         direction,
    LineIntersections& result,
    double             tolerance = 1.e-5);

}

#endif
