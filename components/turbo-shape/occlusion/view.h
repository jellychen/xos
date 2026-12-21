/**
 * @file view.h
 * @brief Cached world-to-model and camera transforms for immutable visibility queries.
 */

#ifndef TS_OCCLUSION_VIEW_H
#define TS_OCCLUSION_VIEW_H

#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>

namespace XOS::TS {

/**
 * @brief Selects the clip-space depth interval of the supplied projection.
 */
enum class OcclusionDepth {
    /**
     * @brief OpenGL depth with the near plane at negative W.
     */
    NEGATIVE_ONE_TO_ONE,

    /**
     * @brief Depth with the near plane at zero.
     */
    ZERO_TO_ONE
};

/**
 * @brief Construct once per instance and camera, then share across read-only queries.
 * @details The view owns its matrices. Replacing it never changes the triangle hierarchy.
 */
class OcclusionView final {
public:

    /**
     * @brief Prepares unbounded sight lines from one perspective eye.
     * @param modelToWorld Finite, invertible affine transform of the indexed model.
     * @param eye World-space camera position, ignored by explicit picking rays.
     * @param bias Fraction in [0, 1) excluded at the target to avoid self-occlusion.
     * @throws std::invalid_argument For invalid transforms, eye coordinates or bias.
     */
    explicit OcclusionView(
        const glm::mat4& modelToWorld = glm::mat4(1),
        glm::vec3        eye          = glm::vec3(0),
        double           bias         = 1e-6);

    /**
     * @brief Clips targets and traces from their near-plane points for either projection type.
     * @param modelToWorld Finite, invertible affine model transform.
     * @param worldToClip Invertible projection times view matrix with forward depth.
     * @param depth Depth convention used when constructing the projection.
     * @param bias Fraction in [0, 1) excluded at the target to avoid self-occlusion.
     * @throws std::invalid_argument For invalid transforms or bias.
     */
    OcclusionView(
        const glm::mat4& modelToWorld,
        const glm::mat4& worldToClip,
        OcclusionDepth   depth = OcclusionDepth::NEGATIVE_ONE_TO_ONE,
        double           bias  = 1e-6);

private:

    friend class Occlusion;

    /**
     * @brief Maps world points and vectors into the unchanged local hierarchy.
     */
    glm::dmat4 world_to_model_;

    /**
     * @brief Camera position in model space when clipping is disabled.
     */
    glm::dvec3 eye_;

    /**
     * @brief Projection times view matrix used only when frustum clipping is active.
     */
    glm::dmat4 world_to_clip_{1};

    /**
     * @brief Third column of the clip-to-model matrix used to unproject depth.
     */
    glm::dvec4 clip_z_{0};

    /**
     * @brief Exclusive segment parameter at the target after subtracting relative bias.
     */
    double end_;

    /**
     * @brief Sign of the model determinant, negative for mirrored winding.
     */
    double orientation_;

    /**
     * @brief True when rays start on the near plane and targets require frustum checks.
     */
    bool clipped_ = false;

    /**
     * @brief Near-plane depth after perspective division, either negative one or zero.
     */
    double near_z_ = -1;
};

}

#endif
