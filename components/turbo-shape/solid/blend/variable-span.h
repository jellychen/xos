/**
 * @file variable-span.h
 * @brief Measures the discrepancy between parameter and spatial Hermite rails.
 * @details Adapted from SmFilletIntersector, SmCrvOnSurf and SmHermiteCurve. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_VARIABLE_SPAN_H
#define TS_SOLID_BLEND_VARIABLE_SPAN_H

#include "variable-crossing.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Cubic Hermite span in local unit coordinates.
 */
template <class Vector>
struct VariableHermite {
    Vector a_, b_, c_, d_;

    /**
     * @brief Sets both endpoints and their parameter-scaled velocities.
     * @param a Initial position.
     * @param b Initial velocity.
     * @param end Final position.
     * @param rate Final velocity.
     */
    VariableHermite(Vector a, Vector b, Vector end, Vector rate) noexcept : a_(a), b_(b) {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
        c_ = -3. * a - 2. * b + 3. * end - rate;
        d_ = 2. * a + b - 2. * end + rate;
    }

    /**
     * @brief Evaluates the power basis in the reference order.
     * @param t Local parameter.
     * @return Position.
     */
    [[nodiscard]] Vector Point(double t) const noexcept {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
        return a_ + t * (b_ + t * (c_ + t * d_));
    }

    /**
     * @brief Applies the Hermite nonzero tangent rule for a first derivative.
     * @param t Local parameter.
     * @param position Position already evaluated at t.
     * @return Derivative, including the small second-derivative replacement.
     */
    [[nodiscard]] Vector Tangent(double t, Vector position) const noexcept {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
        auto   rate  = b_ + t * (2. * c_ + 3. * t * d_);
        double scale = 0.;
        for (int i = 0; i < position.length(); ++i) {
            scale = std::max(scale, std::abs(position[i]));
        }
        const double limit = 1.1 * (1.e-12 * (1. + scale));
        if (glm::dot(rate, rate) < limit * limit) {
            const auto   second = 2. * c_ + 6. * t * d_;
            const double length = glm::length(second);
            if (length > limit) {
                rate = ((t > .5 ? -limit : limit) / length) * second;
            }
        }
        return rate;
    }
};

/**
 * @brief Lifts a parameter-space cubic to the zero-offset support for span comparison.
 * @param chart Mutable planar extension.
 * @param curve Parameter-space interpolant.
 * @param adjust Sample derivatives just inside the endpoints after a through-point correction.
 * @return Hermite interpolant in model space, absent on invalid evaluation.
 */
[[nodiscard]] inline std::optional<VariableHermite<glm::dvec3>>
LiftVariableRail(PlanarSupport& chart, const VariableHermite<glm::dvec2>& curve, bool adjust) {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    const auto evaluate = [&](double t, glm::dvec3& position, glm::dvec3& velocity) {
        const auto uv = curve.Point(t);
        if (!ExtendSupport(chart, uv)) {
            return false;
        }
        const auto jet = chart.Evaluate(uv, 0., 1.);
        if (!jet) {
            return false;
        }
        const auto rate = curve.Tangent(t, uv);
        position        = jet->point_;
        velocity        = rate.x * jet->du_ + rate.y * jet->dv_;
        return true;
    };
    glm::dvec3 a, b, u, v, ignored;
    if (!evaluate(0., a, u) || !evaluate(1., b, v) ||
        (adjust && (!evaluate(.001, ignored, u) || !evaluate(.999, ignored, v)))) {
        return {};
    }
    return VariableHermite<glm::dvec3>{a, u, b, v};
}

/**
 * @brief Compares both unoffset rails in native sample order with early rejection.
 * @param chain Support geometry with persistent chart extensions.
 * @param start Previous station.
 * @param end Candidate station with updated rail velocities.
 * @param step Corrected distance in model units.
 * @param tolerance Intersector approximation tolerance.
 * @param adjust Whether the starting tangent was corrected at a through point.
 * @return Maximum squared deviation or first excessive squared deviation, absent on failed
 * evaluation.
 */
[[nodiscard]] inline std::optional<double> VariableSpanDeviation(
    VariableIntersection& chain,
    const VariableMarch&  start,
    const VariableMarch&  end,
    double                step,
    double                tolerance,
    bool                  adjust) {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    const auto rail = [&](unsigned i) {
        const auto& a = start.rails_[i];
        const auto& b = end.rails_[i];
        return VariableHermite<glm::dvec2>{a.point_, a.rate_ * step, b.point_, b.rate_ * step};
    };
    const std::array uv{rail(0), rail(1)};
    const std::array lifted{
        LiftVariableRail(chain.charts_[0], uv[0], adjust),
        LiftVariableRail(chain.charts_[1], uv[1], adjust)};
    if (!lifted[0] || !lifted[1]) {
        return {};
    }
    double maximum = 0.;
    for (const double t : {.5, .17, .83, .33, .67}) {
        for (unsigned i = 0; i < 2; ++i) {
            const auto& bounds = start.rails_[i];
            const auto  q      = glm::clamp(uv[i].Point(t), bounds.low_, bounds.high_);
            const auto  point  = chain.OffsetPoint(i, q, 0.);
            if (!point) {
                return {};
            }
            const auto diff    = *point - lifted[i]->Point(t);
            const auto squared = glm::dot(diff, diff);
            if (!std::isfinite(squared)) {
                return {};
            }
            maximum = std::max(maximum, squared);
        }
        if (maximum > tolerance * tolerance && step > 1.e-12 * 100.) {
            break;
        }
    }
    return maximum;
}

}

#endif
