/**
 * @file point-solve.h
 * @brief Projects a point within a bounded tensor domain.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_POINT_SOLVE_H
#define TS_SOLID_QUERY_POINT_SOLVE_H

#include "solid/surface/tensor-evaluator.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Local minimum candidate and its Cartesian distance.
 */
struct PointMinimum {
    glm::dvec2 uv_;
    double     distance_;
};

/**
 * @brief Builds the regular open-net seed from both triangles of each control quad.
 * @param tensor Validated control net.
 * @param target Cartesian test point.
 * @param distance Optional distance to the selected control triangle.
 * @return Interpolated Greville parameters of the nearest triangle.
 */
[[nodiscard]] glm::dvec2
PolygonGuess(const Tensor& tensor, glm::dvec3 target, double* distance = nullptr) noexcept;

/**
 * @brief Estimates open-chart parameters along the nearest control vertex's incident legs.
 * @param patch Polynomial support.
 * @param target Cartesian start point.
 * @param loose Distance threshold for terminating a tied row search.
 * @return Greville parameters shifted towards the two adjacent control stations.
 */
[[nodiscard]] glm::dvec2
PolygonLegGuess(TensorEvaluator& patch, glm::dvec3 target, double loose) noexcept;

/**
 * @brief Runs the bounded minimum branch of LocalPointSolve_1.
 * @param patch Borrowed tensor evaluator.
 * @param target Cartesian test point.
 * @param seed Initial parameter guess.
 * @param low Lower parameter bounds.
 * @param high Upper parameter bounds.
 * @param bilinear True for a two by two control net.
 * @return Last local candidate or no value on evaluation failure.
 */
[[nodiscard]] std::optional<PointMinimum> MinimizePoint(
    TensorEvaluator& patch,
    glm::dvec3       target,
    glm::dvec2       seed,
    glm::dvec2       low,
    glm::dvec2       high,
    bool             bilinear) noexcept;

}

#endif
