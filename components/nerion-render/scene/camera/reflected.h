/**
 * @file reflected.h
 * @brief Internal mirrored camera used by planar captures.
 */

#ifndef NXR_RENDER_SCENE_CAMERA_REFLECTED_H
#define NXR_RENDER_SCENE_CAMERA_REFLECTED_H

#include "projection.h"
#include "../../core/matrix.h"

#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

namespace XOS::Nerion {
class Reflector;
}

namespace XOS::Nerion::Detail {

/**
 * @brief Reflect a camera's pose about a plane and use that plane as its near boundary.
 */
class ReflectedCamera final : public Camera {
public:

    /**
     * @brief Construct a right-handed reflected pose with mirrored horizontal frustum offsets.
     * @param source Scene camera whose projection and layers are mirrored.
     * @param aspect Aspect of the source View, independent of capture resolution.
     * @param up Orthonormal world-space up direction of the actual source view transform.
     * @param point Position on the mirror in world space.
     * @param normal Unit front-face normal of the mirror in world space.
     * @param clipBias Near clip bias measured in OpenGL clip units.
     */
    ReflectedCamera(
        const Camera& source,
        float         aspect,
        glm::vec3     up,
        glm::vec3     point,
        glm::vec3     normal,
        float         clipBias);

    /**
     * @brief Return the reflected projection's left, right, bottom and top bounds.
     * @param aspect View aspect already incorporated during construction.
     * @return Near-plane bounds with horizontal asymmetry reversed.
     */
    [[nodiscard]] std::array<float, 4> Bounds(float aspect) const noexcept override;

    /**
     * @brief Return the mirrored up direction to preserve the source camera's roll.
     * @return Unit world-space up vector.
     */
    [[nodiscard]] glm::vec3 Up() const noexcept {
        return up_;
    }

    /**
     * @brief Make the reflected plane the near boundary of a zero-to-one projection.
     * @param projection Unclipped projection with the reflected frustum bounds.
     * @param view World-to-view transform of the mirrored camera.
     * @return Projection with unchanged projected X, Y and W.
     */
    [[nodiscard]] Matrix ClipProjection(const Matrix& projection, const Matrix& view) const;

    /**
     * @brief Optional second surface visible to this capture only.
     * @details Borrowed during draw recording. A secondary camera leaves
     * this null to prevent self-sampling and unbounded mirror recursion.
     */
    const Reflector* secondary_{};

private:

    /**
     * @brief Mirrored local frustum extents and world-space up direction.
     */
    std::array<float, 4> bounds_;
    glm::vec3            up_;

    /**
     * @brief World-space mirror plane facing the reflected objects and normalized clip bias.
     */
    glm::vec4 plane_;
    float     clip_bias_;
};

}  // namespace XOS::Nerion::Detail
#endif
