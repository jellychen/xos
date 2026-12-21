/**
 * @file orthographic.h
 * @brief Orthographic projection with explicit view-space edges.
 */

#ifndef NXR_RENDER_SCENE_CAMERA_ORTHOGRAPHIC_H
#define NXR_RENDER_SCENE_CAMERA_ORTHOGRAPHIC_H

#include "projection.h"

namespace XOS::Nerion {

/**
 * @brief Keeps the on-screen scale of objects independent of their depth.
 */
class OrthographicCamera final : public Camera {
public:

    /**
     * @brief Configures the orthographic volume using the Three.js argument order.
     * @param left Left edge in camera space.
     * @param right Right edge, greater than left.
     * @param top Top edge, greater than bottom.
     * @param bottom Bottom edge in camera space.
     * @param nearPlane Near clip distance along the view axis, zero or positive.
     * @param farPlane Far clip distance along the view axis, greater than nearPlane.
     */
    explicit OrthographicCamera(
        float left      = -1,
        float right     = 1,
        float top       = 1,
        float bottom    = -1,
        float nearPlane = 0.1f,
        float farPlane  = 2000);

    /**
     * @brief Return left, right, bottom and top after applying zoom and the active tile.
     */
    [[nodiscard]] std::array<float, 4> Bounds(float aspect) const noexcept override;

private:

    /**
     * @brief Fixed view-space bounds in projection-matrix order.
     */
    std::array<float, 4> bounds_;
};

}  // namespace XOS::Nerion

#endif
