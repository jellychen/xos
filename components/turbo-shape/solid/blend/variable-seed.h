/**
 * @file variable-seed.h
 * @brief Initializes the spine parameter of a straight rolling-sphere chain.
 * @details Adapted from SMLib SmVariableRadiusFS::LoadInitialValues. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_VARIABLE_SEED_H
#define TS_SOLID_BLEND_VARIABLE_SEED_H

#include "solid/curve/closest.h"
#include "solid/curve/curve-values.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Evaluation parameter and optional new end of a straight spine.
 */
struct VariableSpineRequest {
    /* Parameter after endpoint snapping and destination for extending the original spline. */
    double                parameter_;
    std::optional<double> extension_;
};

/**
 * @brief Applies the endpoint and extension rules of SmCurveBasedFS::EvaluateBaseCurve.
 * @param domain Active interval, including any prior extension.
 * @param parameter Current Newton parameter before endpoint snapping.
 * @return Request to evaluate or rebuild from the original curve, absent on invalid input.
 */
[[nodiscard]] inline std::optional<VariableSpineRequest> RequestVariableSpine(
    glm::dvec2 domain,
    double     parameter) noexcept {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    const auto length = domain.y - domain.x;
    if (!(length > 0.) || !std::isfinite(length) || !std::isfinite(parameter)) {
        return {};
    }
    const auto tolerance = 1.e-12 * (1. + std::abs(domain.x) + std::abs(domain.y));
    if (parameter < domain.x && parameter + tolerance > domain.x) {
        parameter = domain.x;
    }
    if (parameter > domain.y && parameter - tolerance < domain.y) {
        parameter = domain.y;
    }
    if (parameter >= domain.x && parameter <= domain.y) {
        return VariableSpineRequest{parameter, {}};
    }

    /*
     * Double the overshoot, keeping a minimum extension of one tenth of the
     * active span. The source spline is still the original unextended one.
     */
    const auto end = parameter < domain.x
                         ? std::min(parameter - (domain.x - parameter), domain.x - length / 10.)
                         : std::max(parameter + (parameter - domain.y), domain.y + length / 10.);
    if (!std::isfinite(end)) {
        return {};
    }
    return VariableSpineRequest{parameter, end};
}

/**
 * @brief Evaluates an unweighted linear spine from the left, without rational normalization.
 * @param spine Nonrational spline, extended when required.
 * @param t Parameter inside the active domain.
 * @return Position and derivatives through order two, absent on invalid input.
 */
[[nodiscard]] inline auto VariableSpineJet(const Curve& spine, double t) noexcept
    -> std::optional<std::array<glm::dvec3, 5>> {
    const auto& basis  = spine.Space();
    const auto  domain = basis.Range();
    if (basis.Degree() != 1 || !(t >= domain.x && t <= domain.y)) {
        return {};
    }

    const auto                            span     = basis.Span(t, true);
    const auto*                           controls = spine.Controls().data() + span - 1;
    std::array<std::array<double, 17>, 3> rows;
    if (controls[0].w != 1. || controls[1].w != 1. ||
        !FillShortRows<true, true>(basis, span, t, rows)) {
        return {};
    }
    return ReduceCurve<2, glm::dvec3>(rows, controls, 1, false);
}

/**
 * @brief Projection on the current spine, followed by the seed and its Newton bounds.
 */
struct VariableSeed {
    /* Bounded projection and final parameter after any tangent extension. */
    double projected_, parameter_;
    /* Permitted spine parameter range for the current solve. */
    glm::dvec2 bounds_;
};

/**
 * @brief Projects a predicted offset point onto an open, straight piecewise-linear spine.
 * @param spine Current complete or extended spine with a unique closest point.
 * @param point Offset surface position at the first predicted UV.
 * @param extension Nonnegative extension factor of the surface solver.
 * @return Projection, extrapolated parameter and solver bounds, absent on invalid data.
 */
[[nodiscard]] inline std::optional<VariableSeed>
VariableSpineSeed(const Curve& spine, glm::dvec3 point, double extension) {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    if (spine.Space().Degree() != 1 || !(extension >= 0.) || !std::isfinite(extension)) {
        return {};
    }
    const auto hit = ClosestPoint(spine, point);
    if (!hit) {
        return {};
    }
    const auto       domain = spine.Space().Range();
    const auto       extra  = 5. * extension * (domain.y - domain.x);
    const glm::dvec2 bounds{domain.x - extra, domain.y + extra};
    auto             t = hit->parameter_;

    /*
     * The endpoint band has absolute width in native parameter units. Keep
     * the bounded drop for diagnostics and extend from its actual tangent.
     */
    if (t < domain.x + 1.e-12 || t > domain.y - 1.e-12) {
        const auto jet = VariableSpineJet(spine, t);
        if (!jet) {
            return {};
        }
        const auto& direction = (*jet)[1];
        const auto  squared   = glm::dot(direction, direction);
        if (squared >= 1.e-24) {
            t += glm::dot(point - (*jet)[0], direction) / squared;
        }
    }
    if (!std::isfinite(t) || !std::isfinite(bounds.x) || !std::isfinite(bounds.y)) {
        return {};
    }
    return VariableSeed{hit->parameter_, t, bounds};
}

}

#endif
