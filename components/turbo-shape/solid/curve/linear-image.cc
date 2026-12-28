/**
 * @file linear-image.cc
 * @brief Bounds the complete scalar image of collinear positive-weight splines.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "linear-image.h"

#include "projection-net.h"
#include "solid/sketch/arc.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {

/**
 * @brief Each pole stores lower and upper bounds for the weighted scalar and its weight.
 */
using Bounds = std::array<glm::dvec4, 10>;

/**
 * @brief Direction used for outward rounding.
 */
constexpr double kInfinity = std::numeric_limits<double>::infinity();

/**
 * @brief Computes a rounded convex combination for one interval endpoint.
 * @param a First input.
 * @param b Second input.
 * @param direction Positive infinity for upper bounds and negative infinity for lower bounds.
 * @return Outward rounded midpoint.
 */
double Half(double a, double b, double direction) noexcept {
    return std::nextafter(
        std::nextafter(.5 * a, direction) + std::nextafter(.5 * b, direction), direction);
}

/**
 * @brief Bounds one rational Bezier image using subdivision and endpoint witnesses.
 * @param row Homogeneous control bounds copied into local storage.
 * @param degree Active degree.
 * @param accuracy Allowed uncertainty in model units.
 * @param inner Known attained interval.
 * @param outer Accumulated enclosure.
 * @param work Remaining subdivision count.
 * @param depth Current subdivision depth.
 * @return False if precision or work is exhausted.
 */
bool Enclose(
    Bounds       row,
    unsigned     degree,
    double       accuracy,
    glm::dvec2&  inner,
    glm::dvec2&  outer,
    std::size_t& work,
    unsigned     depth = 0) noexcept {
    glm::dvec2 hull(kInfinity, -kInfinity);
    for (unsigned i = 0; i <= degree; ++i) {
        const auto h = row[i];
        if (!(h.z > 0.)) {
            return false;
        }
        const auto lo = std::nextafter(h.x / (h.x < 0. ? h.z : h.w), -kInfinity);
        const auto hi = std::nextafter(h.y / (h.y > 0. ? h.z : h.w), kInfinity);
        if (!std::isfinite(lo) || !std::isfinite(hi)) {
            return false;
        }
        hull.x = std::min(hull.x, lo);
        hull.y = std::max(hull.y, hi);
        if (!i || i == degree) {
            inner.x = std::min(inner.x, hi);
            inner.y = std::max(inner.y, lo);
        }
    }
    if (hull.x >= inner.x - accuracy && hull.y <= inner.y + accuracy) {
        outer.x = std::min(outer.x, hull.x);
        outer.y = std::max(outer.y, hull.y);
        return true;
    }
    if (!work || depth >= 48) {
        return false;
    }
    --work;
    Bounds left{}, right{};
    left[0]       = row[0];
    right[degree] = row[degree];
    for (unsigned k = 1; k <= degree; ++k) {
        for (unsigned j = 0; j <= degree - k; ++j) {
            const auto a = row[j], b = row[j + 1];
            row[j] = {
                Half(a.x, b.x, -kInfinity),
                Half(a.y, b.y, kInfinity),
                Half(a.z, b.z, -kInfinity),
                Half(a.w, b.w, kInfinity)};
        }
        left[k]           = row[0];
        right[degree - k] = row[degree - k];
    }
    return Enclose(left, degree, accuracy, inner, outer, work, depth + 1) &&
           Enclose(right, degree, accuracy, inner, outer, work, depth + 1);
}
}

/**
 * @brief Classifies an exact projected net and encloses the extrema even when the curve doubles
 * back.
 * @param points Ordered planar controls.
 * @param degree Spline degree from one to nine.
 * @param knots Full clamped knots.
 * @param weights Positive weights or empty for polynomial controls.
 * @param roundoff Finite nonnegative allowance for projection roundoff.
 * @return Monostate for a planar image, endpoints for a line or point, or no value on failure.
 */
std::optional<LinearExtent> LinearImage(
    std::span<const glm::dvec2> points,
    unsigned                    degree,
    std::span<const double>     knots,
    std::span<const double>     weights,
    double                      roundoff) {
    if (!CheckControl(points.size(), degree, knots, weights) ||
        !(roundoff >= 0. && std::isfinite(roundoff))) {
        return {};
    }
    const auto origin = points.front();
    double     length = 0.;
    glm::dvec2 axis{};
    for (auto p : points) {
        const auto d    = p - origin;
        const auto norm = SketchDistance({}, d);
        if (!std::isfinite(norm)) {
            return {};
        }
        if (norm >= length) {
            length = norm;
            axis   = d;
        }
    }
    if (length <= roundoff) {
        return PlanarLine{origin, origin};
    }
    axis /= length;

    /*
     * Reject noncollinear nets before allocating a scalar control polygon.
     * Scalar ranges are rounded outward on each separate Bezier span.
     */
    double scale = 1.;
    for (auto p : points) {
        const auto delta = p - origin;
        if (!(std::abs(axis.x * delta.y - axis.y * delta.x) <= roundoff)) {
            return std::monostate{};
        }
        scale = std::max(scale, std::abs(glm::dot(delta, axis)));
    }
    const auto accuracy = std::max(1.e-10, scale * 8192. * std::numeric_limits<double>::epsilon());
    const double            maximum = weights.empty() ? 1. : std::ranges::max(weights);
    std::vector<glm::dvec4> values;
    values.reserve(points.size());
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto   w      = weights.empty() ? 1. : weights[i] / maximum;
        const double scalar = glm::dot(points[i] - origin, axis) * w;
        if (!(std::isfinite(scalar) && w > 0.)) {
            return {};
        }
        values.emplace_back(scalar, 0., 0., w);
    }

    std::vector<double> cuts;
    for (std::size_t i = degree + 1; i < points.size(); ++i) {
        if (knots[i] != knots[i - 1]) {
            cuts.push_back(knots[i]);
        }
    }
    std::span<const glm::dvec4> poles = values;
    std::optional<CurveData>    refined;
    if (!cuts.empty() && values.size() != 1 + (cuts.size() + 1) * degree) {
        refined = Detail::RefineDrawing(degree, knots, poles, cuts);
        if (!refined) {
            return {};
        }
        poles = refined->controls_;
    }
    if (poles.size() != 1 + (cuts.size() + 1) * degree) {
        return {};
    }

    glm::dvec2  extent(kInfinity, -kInfinity);
    std::size_t work = 4096 + 64 * (cuts.size() + 1);
    for (std::size_t i = 0; i + degree < poles.size(); i += degree) {
        Bounds row{};
        for (unsigned j = 0; j <= degree; ++j) {
            const auto h = poles[i + j];
            row[j]       = {h.x, h.x, h.w, h.w};
        }
        glm::dvec2 inner(kInfinity, -kInfinity);
        if (!Enclose(row, degree, accuracy, inner, extent, work)) {
            return {};
        }
    }
    const auto lo = origin + axis * (extent.x - accuracy),
               hi = origin + axis * (extent.y + accuracy);
    if (!std::isfinite(lo.x) || !std::isfinite(lo.y) || !std::isfinite(hi.x) ||
        !std::isfinite(hi.y)) {
        return {};
    }
    return PlanarLine{lo, hi};
}

}
