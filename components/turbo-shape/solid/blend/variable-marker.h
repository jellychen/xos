/**
 * @file variable-marker.h
 * @brief Tests prescribed points against a planar fillet trace span.
 * @details Adapted from SmSurfaceIntersector and SmHermiteCurve. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_VARIABLE_MARKER_H
#define TS_SOLID_BLEND_VARIABLE_MARKER_H

#include "variable-next.h"
#include "solid/curve/local-extremum.h"
#include "solid/nurbs/homogeneous.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Geometry of a prescribed through point or endpoint in trace coordinates.
 */
struct VariableMarker {
    glm::dvec3                center_, tangent_;
    std::array<glm::dvec2, 2> uv_;
    double                    spine_;
};

/**
 * @brief Last comparison reached when testing a marker.
 */
enum class MarkerTest {
    SPACE,
    FIRST_UV,
    SECOND_UV,
    PROJECTION,
    DISTANCE,
    DIRECTION,
    INTERIOR
};

/**
 * @brief Result of the spatial and two parameter-space filters followed by local projection.
 */
struct MarkerMatch {
    MarkerTest test_;
    double     parameter_ = 0., distance_ = 0.;

    /** @return Whether the point is reached in the tracing direction or inside the span. */
    [[nodiscard]] bool Reached() const noexcept {
        return test_ == MarkerTest::DIRECTION || test_ == MarkerTest::INTERIOR;
    }
};

/**
 * @brief Bounds the Bezier control polygon of a complete cubic Hermite segment.
 * @param a First position.
 * @param u First unit-domain derivative.
 * @param b Last position.
 * @param v Last unit-domain derivative.
 * @return Componentwise lower and upper bounds.
 */
template <class Vector>
[[nodiscard]] inline std::array<Vector, 2>
MarkerBounds(Vector a, Vector u, Vector b, Vector v) noexcept {
    const auto p = a + u / 3., q = b - v / 3.;
    return {glm::min(glm::min(a, p), glm::min(q, b)), glm::max(glm::max(a, p), glm::max(q, b))};
}

/**
 * @brief Checks the next marker using the native midpoint projection and directional tests.
 * @param start Current crossing.
 * @param end Proposed following crossing, before any snapping.
 * @param marker Candidate prescribed by the trace.
 * @param tolerance Base spatial approximation tolerance.
 * @return Last comparison and projection data, absent on invalid input.
 */
[[nodiscard]] inline std::optional<MarkerMatch> MatchVariableMarker(
    const VariableCursor& start,
    const VariableCursor& end,
    const VariableMarker& marker,
    double                tolerance) noexcept {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    const auto&  a     = start.march_;
    const auto&  b     = end.march_;
    const double step  = end.parameter_ - start.parameter_;
    const double angle = std::max(start.angle_, end.angle_);
    if (!(step > 0.) || !std::isfinite(step) || !(tolerance > 0.) || !std::isfinite(tolerance) ||
        !std::isfinite(angle) || !Finite(marker.center_) || !Finite(marker.tangent_)) {
        return {};
    }
    if (angle > 0.) {
        tolerance /= std::max(.001, std::tan(angle / 2.));
    }
    const auto u = a.tangent_ * step, v = b.tangent_ * step;
    const auto [low, high] = MarkerBounds(a.center_, u, b.center_, v);
    const auto   size      = glm::abs(b.center_ - a.center_);
    const double length    = std::max({size.x, size.y, size.z});
    const double radius    = tolerance * 2. + length / 4.;
    for (int i = 0; i < 3; ++i) {
        if (low[i] > marker.center_[i] + radius || high[i] < marker.center_[i] - radius) {
            return MarkerMatch{MarkerTest::SPACE};
        }
    }
    for (unsigned i = 0; i < 2; ++i) {
        const auto& first = a.rails_[i];
        const auto& last  = b.rails_[i];
        const auto [lo, hi] =
            MarkerBounds(first.point_, first.rate_ * step, last.point_, last.rate_ * step);
        const auto width  = hi - lo;
        const auto margin = glm::max(width, glm::length(width) / 100.);
        for (int j = 0; j < 2; ++j) {
            const double x = marker.uv_[i][j];
            if (!std::isfinite(x)) {
                return {};
            }
            if (x < lo[j] - margin[j] || x > hi[j] + margin[j]) {
                return MarkerMatch{i ? MarkerTest::SECOND_UV : MarkerTest::FIRST_UV};
            }
        }
    }
    const VariableHermite<glm::dvec3> curve{a.center_, u, b.center_, v};
    const auto evaluate = [&](double t, bool) -> std::optional<std::array<glm::dvec3, 3>> {
        const auto p = curve.Point(t);
        return std::array{p, curve.Tangent(t, p), 2. * curve.c_ + 6. * t * curve.d_};
    };
    const auto singular = [] { return false; };
    const auto t =
        CurveExtremum({0., 1.}, marker.center_, CurveExtremumMode::Minimum, evaluate, singular)
            .Solve(.5);
    if (!t) {
        return MarkerMatch{MarkerTest::PROJECTION};
    }
    const auto   p   = curve.Point(*t);
    const double gap = glm::distance(p, marker.center_);
    if (!std::isfinite(gap)) {
        return {};
    }
    if (gap <= tolerance && glm::dot(marker.tangent_, curve.Tangent(*t, p)) < 0.) {
        return MarkerMatch{MarkerTest::DIRECTION, *t, gap};
    }
    const bool interior = *t >= 1.e-12 && *t <= 1. - 1.e-12 && gap <= length / 2.;
    return MarkerMatch{interior ? MarkerTest::INTERIOR : MarkerTest::DISTANCE, *t, gap};
}

}

#endif
