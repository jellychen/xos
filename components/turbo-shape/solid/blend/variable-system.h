/**
 * @file variable-system.h
 * @brief Forms the five equations of a variable-radius rolling sphere.
 * @details Adapted from SMLib SmVariableRadiusFS and SmFilletSphereSolveENFO. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_VARIABLE_SYSTEM_H
#define TS_SOLID_BLEND_VARIABLE_SYSTEM_H

#include "solid/nurbs/solve-small.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Values at one offset surface parameter pair, in world coordinates.
 */
struct VariableSupport {
    /* Offset point, UV derivatives and oriented unit offset direction. */
    glm::dvec3 point_, du_, dv_, normal_;
};

/**
 * @brief Unclamped Newton equations in first UV, second UV and spine parameter order.
 */
struct VariableSystem {
    using Row = std::array<double, 5>;

    /* Plane, offset coincidence and spine orthogonality equations, in solver order. */
    std::array<Row, 5> jacobian_;
    Row                residual_;

    /* True when every residual satisfies the conversion tolerance at the first support. */
    bool converged_;

    /**
     * @brief Solves for the raw increment before clipping against parameter bounds.
     * @return Five increments, absent for a missing equation or nonfinite solution.
     */
    [[nodiscard]] std::optional<Row> Increment() const noexcept {
        auto rhs = residual_;
        for (auto& value : rhs) {
            value = -value;
        }
        return SolveRows<Row, 5>(jacobian_, rhs);
    }
};

/**
 * @brief Evaluates the offset intersection with a fixed or already adjusted stepping plane.
 * @param a First offset support at the trial UV.
 * @param b Second offset support at the trial UV.
 * @param spine Spine position and first two derivatives at the trial parameter.
 * @param slope Radius derivative in the same parameter.
 * @param plane Plane normal and additive constant in world coordinates.
 * @param tolerance Relative conversion tolerance before scaling.
 * @return Residuals, Jacobian and convergence decision before the Newton update.
 */
[[nodiscard]] inline VariableSystem VariableEquations(
    const VariableSupport&           a,
    const VariableSupport&           b,
    const std::array<glm::dvec3, 3>& spine,
    double                           slope,
    glm::dvec4                       plane,
    double                           tolerance) noexcept {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    const auto& [point, tangent, second] = spine;
    const glm::dvec3 normal(plane);
    const auto       gap = a.point_ - b.point_;
    VariableSystem   system{};

    /*
     * The plane row differentiates only the first UV, even for a varying offset.
     * The spine row retains separate products to preserve cancellation order.
     */
    system.jacobian_[0] = {glm::dot(normal, a.du_), glm::dot(normal, a.dv_), 0., 0., 0.};
    for (int i = 0; i < 3; ++i) {
        system.jacobian_[i + 1] = {
            a.du_[i], a.dv_[i], -b.du_[i], -b.dv_[i], slope * (a.normal_[i] - b.normal_[i])};
    }
    system.jacobian_[4] = {
        -glm::dot(tangent, a.du_),
        -glm::dot(tangent, a.dv_),
        0.,
        0.,
        glm::dot(second, point) + glm::dot(tangent, tangent) - glm::dot(second, a.point_) -
            glm::dot(tangent, a.normal_) * slope};
    system.residual_ = {
        glm::dot(normal, a.point_) + plane.w,
        gap.x,
        gap.y,
        gap.z,
        glm::dot(tangent, point - a.point_)};

    const auto size   = glm::abs(a.point_);
    const auto limit  = tolerance * (1. + std::max({size.x, size.y, size.z}));
    system.converged_ = std::ranges::all_of(
        system.residual_, [limit](double value) { return std::abs(value) < limit; });
    return system;
}

}

#endif
