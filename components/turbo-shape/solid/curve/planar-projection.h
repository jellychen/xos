/**
 * @file planar-projection.h
 * @brief Projects spatial intervals and classifies exact planar geometry.
 * @details C++20 adaptation of SolidCore projection. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_PLANAR_PROJECTION_H
#define TS_SOLID_CURVE_PLANAR_PROJECTION_H

#include "projection.h"
#include "segment.h"

namespace XOS::TS::Solid {

class Body;

/**
 * @brief A direct primitive or a planar control net, implicit for a single Bezier.
 */
using PlanarPiece = std::variant<PlanarLine, CircularArc, ProjectedSpline>;

/**
 * @brief Default shared net budget for one body's drawing.
 */
inline constexpr std::size_t kProjectionNetWork = 4 * 131072 * 33 + 5000 * 5000;

/**
 * @brief Cuts an explicit planar net at on-curve picks, preferring existing knots.
 * @param spline Explicit planar controls and knots.
 * @param picks Unordered sketch locations.
 * @param relative Positive tolerance relative to the control box.
 * @return Ordered clamped pieces, empty for no cut, or no value for invalid data.
 */
[[nodiscard]] std::optional<std::vector<ProjectedSpline>>
SplitSplineAt(const ProjectedSpline& spline, std::span<const glm::dvec2> picks, double relative);

/**
 * @brief Classifies projected spans and merges compatible lines.
 * @param plane Target orthonormal frame.
 * @param pieces Planar spans in traversal order.
 * @param limit Maximum controls per output spline.
 * @param maxCoord Exclusive sketch coordinate limit.
 * @return Images in order or no value on refusal. Unaffordable optional merges are skipped.
 */
[[nodiscard]] std::optional<std::vector<SketchProjection>> ClassifyPieces(
    const PlaneForm&             plane,
    std::span<const PlanarPiece> pieces,
    std::size_t                  limit,
    double                       maxCoord);

/**
 * @brief Classifies projected spans and merges compatible lines.
 * @param plane Target orthonormal frame.
 * @param pieces Planar spans in traversal order.
 * @param limit Maximum controls per output spline.
 * @param maxCoord Exclusive sketch coordinate limit.
 * @param nets Shared control visits remaining after debiting the operation.
 * @return Images in order or no value on refusal. Unaffordable optional merges are skipped.
 */
[[nodiscard]] std::optional<std::vector<SketchProjection>> ClassifyPiecesWithin(
    const PlaneForm&             plane,
    std::span<const PlanarPiece> pieces,
    std::size_t                  limit,
    double                       maxCoord,
    std::size_t&                 nets);

/**
 * @brief Projects a spatial spline interval with endpoint verification.
 * @param curve Positive-weight spatial spline.
 * @param interval Increasing native parameter bounds.
 * @param forward Traverse increasing parameters if true.
 * @param ends Expected spatial endpoints in traversal order.
 * @param plane Target orthonormal frame.
 * @param tolerance Absolute tolerance in model units.
 * @param work Local work units remaining after projection.
 * @return Owned planar spans or no result for exhausted work or unresolved geometry.
 */
[[nodiscard]] std::optional<std::vector<PlanarPiece>> ProjectCurve(
    const Curve&       curve,
    glm::dvec2         interval,
    bool               forward,
    const SpatialLine& ends,
    const PlaneForm&   plane,
    double             tolerance,
    std::size_t&       work);

/**
 * @brief Projects a spatial spline interval with endpoint verification.
 * @param curve Positive-weight spatial spline.
 * @param interval Increasing native parameter bounds.
 * @param forward Traverse increasing parameters if true.
 * @param ends Expected spatial endpoints in traversal order.
 * @param plane Target orthonormal frame.
 * @param tolerance Absolute tolerance in model units.
 * @param work Local work units remaining after projection.
 * @param nets Shared control visits remaining after debiting the operation.
 * @return Owned planar spans or no result for exhausted work or unresolved geometry.
 */
[[nodiscard]] std::optional<std::vector<PlanarPiece>> ProjectCurveWithin(
    const Curve&       curve,
    glm::dvec2         interval,
    bool               forward,
    const SpatialLine& ends,
    const PlaneForm&   plane,
    double             tolerance,
    std::size_t&       work,
    std::size_t&       nets);

/**
 * @brief Projects and classifies an increasing interval with the standard local budget.
 * @param curve Positive-weight spatial spline.
 * @param interval Increasing native parameter bounds.
 * @param ends Expected spatial endpoints in traversal order.
 * @param plane Target orthonormal frame.
 * @param tolerance Absolute tolerance in model units.
 * @param limit Maximum controls per output spline.
 * @param maxCoord Exclusive sketch coordinate limit.
 * @return Images, empty for unresolved geometry or no value on refusal.
 */
[[nodiscard]] std::optional<std::vector<SketchProjection>> ProjectedPart(
    const Curve&       curve,
    glm::dvec2         interval,
    const SpatialLine& ends,
    const PlaneForm&   plane,
    double             tolerance,
    std::size_t        limit,
    double             maxCoord);

/**
 * @brief Projects one retained edge without changing the source body.
 * @param body Immutable boundary snapshot.
 * @param plane Target orthonormal frame.
 * @param index Edge index in the snapshot.
 * @param tolerance Absolute tolerance in model units.
 * @param limit Maximum controls per output spline.
 * @param maxCoord Exclusive sketch coordinate limit.
 * @return Images, empty for missing or unresolved edges or no value on refusal.
 */
[[nodiscard]] std::optional<std::vector<SketchProjection>> ProjectedEdge(
    const Body&      body,
    const PlaneForm& plane,
    std::size_t      index,
    double           tolerance,
    std::size_t      limit,
    double           maxCoord);

/**
 * @brief Projects one retained edge without changing the source body.
 * @param body Immutable boundary snapshot.
 * @param plane Target orthonormal frame.
 * @param index Edge index in the snapshot.
 * @param tolerance Absolute tolerance in model units.
 * @param limit Maximum controls per output spline.
 * @param maxCoord Exclusive sketch coordinate limit.
 * @param nets Shared control visits remaining after debiting the operation.
 * @return Images, empty for missing or unresolved edges or no value on refusal.
 */
[[nodiscard]] std::optional<std::vector<SketchProjection>> ProjectedEdgeWithin(
    const Body&      body,
    const PlaneForm& plane,
    std::size_t      index,
    double           tolerance,
    std::size_t      limit,
    double           maxCoord,
    std::size_t&     nets);

}

#endif
