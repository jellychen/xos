/**
 * @file drop-pole.h
 * @brief Resolves multiple parameters representing one collapsed surface boundary.
 */

#ifndef TS_SOLID_QUERY_DROP_POLE_H
#define TS_SOLID_QUERY_DROP_POLE_H

#include "solid/surface/tensor-evaluator.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Tests and resolves exactly collapsed clamped tensor sides.
 */
struct DropPole {
    /**
     * @brief Checks that all controls of a natural boundary represent one point.
     * @param net Valid tensor chart.
     * @param axis Fixed parameter, zero for U or one for V.
     * @param parameter Candidate boundary coordinate.
     * @return True for an exactly coincident polynomial boundary row.
     */
    [[nodiscard]] static bool Collapsed(const Tensor& net, int axis, double parameter) noexcept;

    /**
     * @brief Chooses a pole parameter matching the outgoing tangent.
     * @param patch Polynomial chart.
     * @param uv First global solution.
     * @param tangent Forward spatial direction.
     * @return Adjusted solution, unchanged regular start or no value on failed refinement.
     */
    [[nodiscard]] static std::optional<glm::dvec2>
    Start(TensorEvaluator& patch, glm::dvec2 uv, glm::dvec3 tangent) noexcept;
};

}

#endif
