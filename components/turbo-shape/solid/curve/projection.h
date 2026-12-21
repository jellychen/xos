/**
 * @file projection.h
 * @brief Projects planar control splines between world frames and preserves linear extrema.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_PROJECTION_H
#define TS_SOLID_CURVE_PROJECTION_H

#include "circular-arc.h"
#include "curve.h"
#include "projected-spline.h"

#include "solid/surface/plane.h"

namespace XOS::TS::Solid {

/**
 * @brief Describes how two orthonormal planes appear under orthographic projection.
 */
struct PlaneRelation {
    /**
     * @brief Parallel normals, rank-one projection and reversed normal orientation.
     */
    bool parallel_, edge_on_, flip_;
};

/**
 * @brief Identifies a control net charged against the shared large-edge budget.
 * @param curve Native spatial spline.
 * @return True above 4096 native controls.
 */
[[nodiscard]] bool IsBigNet(const Curve& curve) noexcept;

/**
 * @brief Compares plane normals at the sketch angular thresholds.
 * @param source Orthonormal source frame.
 * @param target Orthonormal destination frame.
 * @return Orientation and rank information.
 */
[[nodiscard]] PlaneRelation RelatePlanes(const PlaneForm& source, const PlaneForm& target) noexcept;

/**
 * @brief Applies a single affine map to a sequence of sketch points.
 * @param source Orthonormal source frame.
 * @param target Orthonormal destination frame.
 * @param points Borrowed source coordinates.
 * @return Projected target-plane coordinates in input order.
 */
[[nodiscard]] std::vector<glm::dvec2>
ProjectPoints(const PlaneForm& source, const PlaneForm& target, std::span<const glm::dvec2> points);

/**
 * @brief Projects a control spline and checks its resulting sketch representation.
 * @param source Orthonormal source frame.
 * @param target Orthonormal destination frame.
 * @param points Borrowed Cartesian control points.
 * @param degree Requested degree from one through nine.
 * @param knots Full clamped knots or empty for an implicit uniform curve.
 * @param weights Positive weights with explicit knots, empty for polynomial curves.
 * @param collapse Allow collapse to complete lines and points.
 * @param maxCoord Exclusive absolute coordinate bound.
 * @return Owned projected geometry or no value when the representation is invalid.
 */
[[nodiscard]] std::optional<SketchProjection> ProjectControl(
    const PlaneForm&            source,
    const PlaneForm&            target,
    std::span<const glm::dvec2> points,
    unsigned                    degree,
    std::span<const double>     knots    = {},
    std::span<const double>     weights  = {},
    bool                        collapse = true,
    double                      maxCoord = 1.e9);

/**
 * @brief Projects a connected cubic chain and combines its complete linear image.
 * @param source Orthonormal source frame.
 * @param target Orthonormal destination frame.
 * @param pieces Connected cubic Bezier control arrays.
 * @param collapse Allow collapse to complete lines and points.
 * @param maxCoord Exclusive absolute coordinate bound.
 * @return Ordered geometry or no value when any piece fails.
 */
[[nodiscard]] std::optional<std::vector<SketchProjection>> ProjectBeziers(
    const PlaneForm&             source,
    const PlaneForm&             target,
    std::span<const PlanarCubic> pieces,
    bool                         collapse = true,
    double                       maxCoord = 1.e9);

/**
 * @brief Fits in the original plane before projecting the cubic controls.
 * @param source Orthonormal source frame.
 * @param target Orthonormal destination frame.
 * @param points Source interpolation samples.
 * @param periodic Use periodic end conditions for an explicitly closed input.
 * @param limit Maximum controls per output spline.
 * @param collapse Allow collapse to complete lines and points.
 * @param maxCoord Exclusive absolute coordinate bound.
 * @return Exact projected fit pieces or no value on fitting or classification failure.
 */
[[nodiscard]] std::optional<std::vector<SketchProjection>> ProjectFit(
    const PlaneForm&            source,
    const PlaneForm&            target,
    std::span<const glm::dvec2> points,
    bool                        periodic = false,
    std::size_t                 limit    = 16384,
    bool                        collapse = true,
    double                      maxCoord = 1.e9);

/**
 * @brief Projects a connected circle chain to an ellipse, rational conics or a complete line.
 * @param source Orthonormal source plane.
 * @param target Orthonormal projection plane.
 * @param arcs Ordered arcs on one circle, turning in the same direction.
 * @param maxCoord Exclusive sketch coordinate limit.
 * @return Ordered exact images or no value for an invalid chain or failed classification.
 */
[[nodiscard]] std::optional<std::vector<SketchProjection>> ProjectArcs(
    const PlaneForm&             source,
    const PlaneForm&             target,
    std::span<const CircularArc> arcs,
    double                       maxCoord = 1.e9);

}

#endif
