/**
 * @file points.h
 * @brief Measures finite sketch and model points with explicit rounding and degeneracy checks.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_DATUM_POINTS_H
#define TS_SOLID_DATUM_POINTS_H

#include <array>
#include <optional>
#include <span>
#include <utility>
#include <vector>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Euclidean distance with a conservative absolute rounding error.
 */
struct MeasuredDistance {
    /**
     * @brief Rounded distance and outward error bound in model units.
     */
    double value_, bound_;
};

/**
 * @brief Scales before normalization so even subnormal directions are usable.
 * @param v World direction.
 * @return Unit vector or no value for zero or nonfinite input.
 */
[[nodiscard]] std::optional<glm::dvec3> UnitDirection(glm::dvec3 v) noexcept;

/**
 * @brief Bounds each subtraction, square, sum and square root by outward rounding.
 * @param a First point.
 * @param b Second point.
 * @return Distance and error bound or no value on overflow.
 */
[[nodiscard]] std::optional<MeasuredDistance> PointDistance(glm::dvec3 a, glm::dvec3 b) noexcept;

/**
 * @brief Compares rounded point distance with the inclusive tolerance.
 * @param a First point.
 * @param b Second point.
 * @param tolerance Largest accepted distance.
 * @return Comparison result or no value on invalid distances.
 */
[[nodiscard]] std::optional<bool> PointsMeet(glm::dvec3 a, glm::dvec3 b, double tolerance) noexcept;

/**
 * @brief Computes the midpoint of the coordinate bounds, skipping nonfinite points.
 * @param points World samples.
 * @return Bounding box centre if any point is finite.
 */
[[nodiscard]] std::optional<glm::dvec3> PointBoundsCenter(
    std::span<const glm::dvec3> points) noexcept;

/**
 * @brief Averages two or more model points.
 * @param points Equally weighted points.
 * @return Mean world position or no value on invalid data.
 */
[[nodiscard]] std::optional<glm::dvec3> Centroid(std::span<const glm::dvec3> points) noexcept;

/**
 * @brief Computes a displacement in sketch coordinates.
 * @param from Start point.
 * @param to End point.
 * @return Finite displacement if representable.
 */
[[nodiscard]] std::optional<glm::dvec2> PointDisplacement(glm::dvec2 from, glm::dvec2 to) noexcept;

/**
 * @brief Measures the mean radial distance to a planar centroid.
 * @param points Nonempty sketch samples.
 * @return Centroid and mean distance or no value for invalid samples.
 */
[[nodiscard]] std::optional<std::pair<glm::dvec2, double>> CentroidAndMeanRadius(
    std::span<const glm::dvec2> points) noexcept;

/**
 * @brief Projects a query onto a planar polyline, retaining the first match on ties.
 * @param point Query position.
 * @param points Polyline vertices in order.
 * @return Distance and foot or no value on invalid data.
 */
[[nodiscard]] std::optional<std::pair<double, glm::dvec2>> PolylineClosestPoint(
    glm::dvec2                  point,
    std::span<const glm::dvec2> points) noexcept;

/**
 * @brief Simplifies a spatial polyline using the original sample order.
 * @param points Borrowed samples, with a repeated first point for a closed polyline.
 * @param tolerance Maximum allowed deviation of an omitted sample from its chord.
 * @param minStep Merge shorter retained steps only after rechecking every source point.
 * @return A subsequence with both endpoints and any closed-loop turn retained.
 */
[[nodiscard]] std::vector<glm::dvec3>
SimplifyPolyline(std::span<const glm::dvec3> points, double tolerance, double minStep = 0.);

/**
 * @brief Finds a point of a trace inside the variable-radius band around a finite axis.
 * @param trace Endpoints in traversal order.
 * @param axis Band center segment. A collapsed axis uses the first radius.
 * @param radii Nonnegative radii at the two ends, interpolated along the axis.
 * @return Contact on the trace or no value on a miss or invalid input.
 */
[[nodiscard]] std::optional<glm::dvec2> SegmentBandContact(
    const std::array<glm::dvec2, 2>& trace,
    const std::array<glm::dvec2, 2>& axis,
    glm::dvec2                       radii) noexcept;

}

#endif
