/**
 * @file line-solve.h
 * @brief Defines a bounded line and surface system in T, U and V.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_LINE_SOLVE_H
#define TS_SOLID_QUERY_LINE_SOLVE_H

#include "line-hit.h"
#include "roll-chart.h"

#include "solid/surface/tensor-evaluator.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Local solve on one surface box with the corresponding line interval.
 */
struct LineSolve {
    /**
     * @brief Borrowed tensor, line origin and unit direction.
     */
    TensorEvaluator& patch_;
    glm::dvec3       origin_, direction_;

    /**
     * @brief Lower and upper TUV corners and permitted model-space error.
     */
    glm::dvec3 low_, high_;
    double     tolerance_;

    /**
     * @brief Optional cylindrical position map for a compatible fillet tensor.
     */
    const RollChart* chart_ = nullptr;

    /**
     * @brief Evaluates the support using analytic positions when available.
     * @param uv Native surface coordinates.
     * @param second Include second derivatives in the tensor evaluation.
     * @return Position and tensor derivatives, or no value outside the patch.
     */
    [[nodiscard]] std::optional<SurfaceJet> Evaluate(glm::dvec2 uv, bool second) const noexcept;

    /**
     * @brief Computes the projected guess and any center restarts for this rectangle.
     * @param values Caller-owned TUV seed buffer.
     * @return Number of active entries in evaluation order.
     */
    [[nodiscard]] unsigned Seeds(std::array<glm::dvec3, 4>& values) const noexcept;

    /**
     * @brief Projects seeds onto the tangent plane and solves the bounded three-variable system.
     * @return A meeting within tolerance or no value when the local search fails.
     */
    [[nodiscard]] std::optional<LineHit> Intersect() const noexcept;

    /**
     * @brief Starts a local intersection at a specific parameter triple.
     * @param seed Signed line distance and native surface parameters.
     * @return Best verified local meeting or no value.
     */
    [[nodiscard]] std::optional<LineHit> From(glm::dvec3 seed) const noexcept;
};

}

#endif
