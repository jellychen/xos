/**
 * @file variable-plane.h
 * @brief Couples the rolling-sphere equations to the fixed and adjusting section planes.
 * @details Adapted from SmFilletSolver::StepSolve and SmFilletSphereSolveENFO. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_VARIABLE_PLANE_H
#define TS_SOLID_BLEND_VARIABLE_PLANE_H

#include "variable-newton.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Builds the trial plane at a signed distance along the accepted centerline tangent.
 * @param center Previous world-space center.
 * @param tangent Derivative stored at the previous station.
 * @param step Signed marching step.
 * @return Plane coefficients with the additive constant last.
 */
[[nodiscard]] inline glm::dvec4
VariableTrialPlane(glm::dvec3 center, glm::dvec3 tangent, double step) noexcept {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    return {tangent, -glm::dot(center + step * tangent, tangent)};
}

/**
 * @brief Recomputes the stepping plane while keeping the preceding normal orientation.
 * @param previous Most recent plane normal, initially the accepted tangent.
 * @param first First support evaluated at the first UV pair.
 * @param second Second support evaluated at the same first UV pair, not its contact pair.
 * @return Plane through the midpoint or no value for a singular or nonfinite support.
 * @details Restricted to regular charts. Singular derivatives require separate normal
 * evaluation and cannot be replaced by the orientation-adjusted radius direction.
 */
[[nodiscard]] inline std::optional<glm::dvec4> VariableRetryPlane(
    glm::dvec3             previous,
    const VariableSupport& first,
    const VariableSupport& second) noexcept {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    const auto unit = [](const VariableSupport& surface) -> std::optional<glm::dvec3> {
        auto       normal  = glm::cross(surface.du_, surface.dv_);
        const auto squared = glm::dot(normal, normal);
        if (!(squared >= 1.e-24) || !std::isfinite(squared)) {
            return {};
        }
        if (std::abs(squared - 1.) > 1.e-24) {
            normal /= std::sqrt(squared);
        }
        return normal;
    };
    const auto a = unit(first), b = unit(second);
    if (!a || !b) {
        return {};
    }

    /*
     * The cross product is deliberately not unitized. Its magnitude also
     * scales the plane residual used by the convergence test.
     */
    auto       normal    = glm::cross(*a, *b);
    const auto alignment = glm::dot(normal, previous);
    if (alignment < 0.) {
        /*
         * GLM 1.0.3 implements vector negation as zero minus the vector.
         * Negate each scalar to preserve the native sign bit on zero.
         */
        normal = {-normal.x, -normal.y, -normal.z};
    }
    const auto constant = -glm::dot(normal, (first.point_ + second.point_) / 2.);
    if (!std::isfinite(alignment) || !std::isfinite(constant) || normal == glm::dvec3(0.)) {
        return {};
    }
    return glm::dvec4(normal, constant);
}

/**
 * @brief Tries the fixed section plane and restarts at the original seed on nonconvergence.
 * @param seed Initial two UV pairs and spine parameter.
 * @param lower Lower bounds of the nonperiodic channels.
 * @param upper Upper bounds of the nonperiodic channels.
 * @param plane Initial coefficients from VariableTrialPlane.
 * @param tolerance Acceptable sum of absolute residuals.
 * @param evaluate Callable taking parameters, mutable plane and adjustment flag. In the
 * adjusting pass it must update the plane before evaluating the equations.
 * @return Final solve state or no result if the evaluator cannot certify its inputs.
 */
template <class Evaluate>
[[nodiscard]] std::optional<VariableSolution> IntersectVariableStep(
    const VariableSystem::Row& seed,
    const VariableSystem::Row& lower,
    const VariableSystem::Row& upper,
    glm::dvec4                 plane,
    double                     tolerance,
    Evaluate&&                 evaluate) {
    for (bool adjust : {false, true}) {
        auto result = SolveVariableStep(seed, lower, upper, tolerance, [&](const auto& parameters) {
            return evaluate(parameters, plane, adjust);
        });
        if (!result || result->accepted_ || adjust) {
            return result;
        }
    }
    return {};
}

}

#endif
