/**
 * @file view.cc
 * @brief Validates affine instances and caches the inverse column used to unproject depth.
 */

#include "view.h"

#include <cmath>
#include <stdexcept>

#include <glm/gtc/matrix_inverse.hpp>

namespace XOS::TS {
namespace {

/**
 * @brief Checks all coefficients, including those produced by a singular inverse.
 * @param matrix Transform to inspect.
 * @return True when every column has four finite values.
 */
[[nodiscard]] bool IsFinite(const glm::dmat4& matrix) noexcept {
    /*
     * Inspect the homogeneous row as well as the Cartesian part.
     */
    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row) {
            if (!std::isfinite(matrix[column][row])) {
                return false;
            }
        }
    }
    return true;
}

}

/**
 * @brief Inverts an instance once and maps the eye into model coordinates.
 * @param modelToWorld Affine transform of local vertices.
 * @param eye Camera position in world coordinates.
 * @param bias Relative exclusion at the end of a visibility segment.
 * @throws std::invalid_argument For a non-affine or singular model, invalid eye or bias.
 */
OcclusionView::OcclusionView(const glm::mat4& modelToWorld, glm::vec3 eye, double bias)
    : end_(1 - bias) {
    /*
     * Use double for cancellation between large translations and camera positions.
     * Only affine inverses preserve a common ray parameter in both coordinate systems.
     */
    const glm::dmat4 model(modelToWorld);
    const double     determinant = glm::determinant(glm::dmat3(model));
    if (!IsFinite(model) || model[0].w != 0 || model[1].w != 0 || model[2].w != 0 ||
        model[3].w != 1 || determinant == 0 || !std::isfinite(eye.x) || !std::isfinite(eye.y) ||
        !std::isfinite(eye.z) || !(bias >= 0 && bias < 1)) {
        throw std::invalid_argument("Invalid occlusion instance, camera or bias");
    }
    world_to_model_ = glm::affineInverse(model);
    if (!IsFinite(world_to_model_)) {
        throw std::invalid_argument("Invalid inverse occlusion transform");
    }
    eye_         = glm::dvec3(world_to_model_ * glm::dvec4(eye, 1));
    orientation_ = determinant < 0 ? -1 : 1;
}

/**
 * @brief Caches the one inverse column needed to move a target to the near plane.
 * @param modelToWorld Affine transform of local vertices.
 * @param worldToClip Forward-depth camera transform.
 * @param depth Clip-space depth convention.
 * @param bias Relative exclusion at the end of a visibility segment.
 * @throws std::invalid_argument For invalid transforms or bias.
 */
OcclusionView::OcclusionView(
    const glm::mat4& modelToWorld,
    const glm::mat4& worldToClip,
    OcclusionDepth   depth,
    double           bias)
    : OcclusionView(modelToWorld, glm::vec3(0), bias) {
    /*
     * Only clip Z changes during unprojection. Keeping its column avoids a second
     * full matrix product per target and works for off-axis frusta as well.
     */
    world_to_clip_ = glm::dmat4(worldToClip);
    if (!IsFinite(world_to_clip_) || glm::determinant(world_to_clip_) == 0) {
        throw std::invalid_argument("Invalid occlusion projection");
    }

    /*
     * Check the composite transform before retaining its depth column.
     */
    const glm::dmat4 clipToModel = world_to_model_ * glm::inverse(world_to_clip_);
    if (!IsFinite(clipToModel)) {
        throw std::invalid_argument("Invalid inverse occlusion projection");
    }
    clip_z_  = clipToModel[2];
    near_z_  = depth == OcclusionDepth::ZERO_TO_ONE ? 0 : -1;
    clipped_ = true;
}

}
