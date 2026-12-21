/**
 * @file sweep-frame.h
 * @brief Rotation-minimizing frames shared by Tube and curve extrusions.
 */

#ifndef NXR_RENDER_SCENE_PRIMITIVE_SWEEP_FRAME_H
#define NXR_RENDER_SCENE_PRIMITIVE_SWEEP_FRAME_H

#include "../../core/vec3.h"

#include <glm/vec3.hpp>

#include <functional>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief Orthonormal cross-section basis at a centerline sample.
 */
struct SweepFrame {
    /**
     * @brief Centerline position in geometry-local coordinates.
     */
    glm::dvec3 center_;

    /**
     * @brief Forward unit tangent along the centerline.
     */
    glm::dvec3 tangent_;

    /**
     * @brief Right-handed section axes perpendicular to tangent_.
     */
    glm::dvec3 normal_;
    glm::dvec3 binormal_;
};

/**
 * @brief Sample a curve and parallel transport its cross-section basis.
 * @param path Function of normalized arc length in [0, 1].
 * @param segments Number of longitudinal intervals.
 * @param closed Join the last sample to the first and distribute the remaining frame twist.
 * @return One frame per section including both endpoints.
 */
[[nodiscard]] std::vector<SweepFrame>
BuildSweepFrames(const std::function<Vec3(double)>& path, unsigned segments, bool closed);

}  // namespace XOS::Nerion::Detail
#endif
