/**
 * @file points.cc
 * @brief Measures finite sketch and model points with explicit rounding and degeneracy checks.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "points.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {

/**
 * @brief Rounds a positive magnitude toward larger representable values.
 * @param x Rounded magnitude.
 * @return Upper endpoint.
 */
double Up(double x) noexcept {
    return std::nextafter(x, std::numeric_limits<double>::infinity());
}

/**
 * @brief Rounds a nonnegative magnitude down without leaving the positive half-line.
 * @param x Rounded magnitude.
 * @return Lower endpoint.
 */
double Down(double x) noexcept {
    return std::nextafter(x, 0.);
}
}

/**
 * @brief Scales before normalization so even subnormal directions are usable.
 * @param v World direction.
 * @return Unit vector or no value for zero or nonfinite input.
 */
std::optional<glm::dvec3> UnitDirection(glm::dvec3 v) noexcept {
    const auto scale = std::max({std::abs(v.x), std::abs(v.y), std::abs(v.z)});
    if (!(scale > 0. && std::isfinite(scale))) {
        return {};
    }
    v /= scale;
    const auto n = glm::length(v);
    if (!(n > 0.)) {
        return {};
    }
    return v / n;
}

/**
 * @brief Bounds each subtraction, square, sum and square root by outward rounding.
 * @param a First point.
 * @param b Second point.
 * @return Distance and error bound or no value on overflow.
 */
std::optional<MeasuredDistance> PointDistance(glm::dvec3 a, glm::dvec3 b) noexcept {
    const auto v     = glm::abs(b - a);
    const auto value = glm::length(v);
    if (!std::isfinite(value)) {
        return {};
    }
    double low = 0., high = 0.;
    for (int i = 0; i < 3; ++i) {
        const auto l = Down(v[i]), h = Up(v[i]);
        low  = Down(low + Down(l * l));
        high = Up(high + Up(h * h));
    }
    const auto error = Up(std::max(Up(std::sqrt(high)) - value, value - Down(std::sqrt(low))));
    if (!std::isfinite(error)) {
        return {};
    }
    return MeasuredDistance{value, error};
}

/**
 * @brief Compares rounded point distance with the inclusive tolerance.
 * @param a First point.
 * @param b Second point.
 * @param tolerance Largest accepted distance.
 * @return Comparison result or no value on invalid distances.
 */
std::optional<bool> PointsMeet(glm::dvec3 a, glm::dvec3 b, double tolerance) noexcept {
    const auto d = PointDistance(a, b);
    if (!d) {
        return {};
    }
    return d->value_ <= tolerance;
}

/**
 * @brief Computes the midpoint of the coordinate bounds, skipping nonfinite points.
 * @param points World samples.
 * @return Bounding box centre if any point is finite.
 */
std::optional<glm::dvec3> PointBoundsCenter(std::span<const glm::dvec3> points) noexcept {
    glm::dvec3 low{std::numeric_limits<double>::infinity()}, high = -low;
    for (const auto p : points) {
        if (std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z)) {
            low  = glm::min(low, p);
            high = glm::max(high, p);
        }
    }
    if (low.x > high.x) {
        return {};
    }
    return glm::dvec3{
        std::midpoint(low.x, high.x), std::midpoint(low.y, high.y), std::midpoint(low.z, high.z)};
}

/**
 * @brief Averages two or more model points.
 * @param points Equally weighted points.
 * @return Mean world position or no value on invalid data.
 */
std::optional<glm::dvec3> Centroid(std::span<const glm::dvec3> points) noexcept {
    if (points.size() < 2) {
        return {};
    }
    glm::dvec3 sum{};
    for (const auto p : points) {
        sum += p;
    }
    if (!std::isfinite(sum.x) || !std::isfinite(sum.y) || !std::isfinite(sum.z)) {
        return {};
    }
    return sum / double(points.size());
}

/**
 * @brief Computes a displacement in sketch coordinates.
 * @param from Start point.
 * @param to End point.
 * @return Finite displacement if representable.
 */
std::optional<glm::dvec2> PointDisplacement(glm::dvec2 from, glm::dvec2 to) noexcept {
    const auto d = to - from;
    if (!std::isfinite(d.x) || !std::isfinite(d.y)) {
        return {};
    }
    return d;
}

/**
 * @brief Measures the mean radial distance to a planar centroid.
 * @param points Nonempty sketch samples.
 * @return Centroid and mean distance or no value for invalid samples.
 */
std::optional<std::pair<glm::dvec2, double>> CentroidAndMeanRadius(
    std::span<const glm::dvec2> points) noexcept {
    if (points.empty()) {
        return {};
    }
    glm::dvec2 sum{};
    for (const auto p : points) {
        sum += p;
    }
    const auto centre = sum / double(points.size());
    double     radius = 0.;
    for (const auto p : points) {
        radius += glm::distance(p, centre);
    }
    if (!std::isfinite(radius)) {
        return {};
    }
    return std::pair{centre, radius / double(points.size())};
}

/**
 * @brief Projects a query onto a planar polyline, retaining the first match on ties.
 * @param point Query position.
 * @param points Polyline vertices in order.
 * @return Distance and foot or no value on invalid data.
 */
std::optional<std::pair<double, glm::dvec2>> PolylineClosestPoint(
    glm::dvec2                  point,
    std::span<const glm::dvec2> points) noexcept {
    if (points.empty()) {
        return {};
    }
    auto best     = points.front();
    auto distance = glm::distance(point, best);
    if (!std::isfinite(distance)) {
        return {};
    }
    for (std::size_t i = 1; i < points.size(); ++i) {
        const auto a = points[i - 1], v = points[i] - a;
        const auto sq   = glm::dot(v, v);
        const auto t    = sq < 1.e-24 ? 0. : std::clamp(glm::dot(v, point - a) / sq, 0., 1.);
        const auto foot = a + t * v;
        const auto d    = glm::distance(point, foot);
        if (!std::isfinite(d) || !std::isfinite(sq)) {
            return {};
        }
        if (d < distance) {
            distance = d;
            best     = foot;
        }
    }
    return std::pair{distance, best};
}

}
